#include <stdafx.h>
#include <cpu/ppc_context.h>
#include <os/logger.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#ifdef __ANDROID__
#include <os/android/storage_android.h>
#endif

extern "C" {
PPC_FUNC_IMPL(__imp__sub_828844E8);
}

PPC_EXTERN_FUNC(sub_8282C960);
PPC_EXTERN_FUNC(sub_8282C818);
PPC_EXTERN_FUNC(sub_8282C9E0);

namespace
{
    constexpr uint32_t kGuestAddrZeroFloat = 0x82000DD8U;
    constexpr uint32_t kGuestAddrOneFloat = 0x82043708U;
    constexpr uint32_t kGuestAddrTwoFloat = 0x820013A0U;
    constexpr uint32_t kGuestAddrVecOne = 0x82046020U;
    constexpr uint32_t kMoppStackFrameSize = 1296U;

    alignas(16) constexpr uint8_t kGuestVectorByteSwap[16] =
    {
        0x0F, 0x0E, 0x0D, 0x0C, 0x0B, 0x0A, 0x09, 0x08,
        0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00
    };

    bool UseNativeHavokMopp()
    {
#ifdef __ANDROID__
        static const bool s_enabled = []()
        {
            std::error_code error;
            const bool disabled = std::filesystem::exists(
                os::android::GetDataRoot() / "native_havok_mopp.disabled", error);
            LOGF("Native Havok MOPP raycast hook {}.",
                disabled ? "disabled by native_havok_mopp.disabled" : "enabled (sub_828844E8)");
            return !disabled;
        }();
        return s_enabled;
#else
        return true;
#endif
    }

    inline float LoadGuestF32(const uint8_t* base, uint32_t addr) noexcept
    {
        const uint32_t bits = PPC_LOAD_U32(addr);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    inline void StoreGuestF32(uint8_t* base, uint32_t addr, float value) noexcept
    {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        PPC_STORE_U32(addr, bits);
    }

    inline simde__m128 LoadAlignedGuestVecPS(const uint8_t* base, uint32_t guestAddr, simde__m128i swapMask) noexcept
    {
        return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
            simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(base + (guestAddr & ~0xFU))),
            swapMask));
    }

    inline void StoreAlignedGuestVecPS(uint8_t* base, uint32_t guestAddr, simde__m128 value, simde__m128i swapMask) noexcept
    {
        simde_mm_store_si128(
            reinterpret_cast<simde__m128i*>(base + (guestAddr & ~0xFU)),
            simde_mm_shuffle_epi8(simde_mm_castps_si128(value), swapMask));
    }

    inline bool AllLanesSafeNoDenorm(simde__m128 v) noexcept
    {
        // Guard inputs >= 2^-32 (0x2F800000) and finite (< 0x7F800000), or exact +/-0.0f.
        // Inputs in this range cannot produce subnormal outputs on add/sub/mul/madd in ray clipping.
        const simde__m128i absBits = simde_mm_and_si128(
            simde_mm_castps_si128(v), simde_mm_set1_epi32(0x7FFFFFFF));
        const simde__m128i isZero = simde_mm_cmpeq_epi32(absBits, simde_mm_setzero_si128());
        const simde__m128i geMin = simde_mm_cmpgt_epi32(absBits, simde_mm_set1_epi32(0x2F7FFFFF));
        const simde__m128i ltInf = simde_mm_cmplt_epi32(absBits, simde_mm_set1_epi32(0x7F800000));
        const simde__m128i safe = simde_mm_or_si128(isZero, simde_mm_and_si128(geMin, ltInf));
        return simde_mm_movemask_epi8(safe) == 0xFFFF;
    }

    [[gnu::noinline]] simde__m128 InterpolateVecSlowFTZ(
        PPCContext& ctx, simde__m128 vT, simde__m128 vOne, simde__m128 vStart, simde__m128 vEnd) noexcept
    {
        ctx.fpscr.enableFlushModeUnconditional();
        const simde__m128 oneMinusT = simde_mm_sub_ps(vOne, vT);
        const simde__m128 term1 = simde_mm_mul_ps(oneMinusT, vStart);
        const simde__m128 res = simde_mm_add_ps(simde_mm_mul_ps(vT, vEnd), term1);
        ctx.fpscr.disableFlushModeUnconditional();
        return res;
    }

    inline simde__m128 InterpolateVecWithFTZ(
        PPCContext& ctx, float t, simde__m128 vOne, simde__m128 vStart, simde__m128 vEnd) noexcept
    {
        const simde__m128 vT = simde_mm_set1_ps(t);
        const bool fastPath = AllLanesSafeNoDenorm(vT) && AllLanesSafeNoDenorm(vOne)
            && AllLanesSafeNoDenorm(vStart) && AllLanesSafeNoDenorm(vEnd);
        if (fastPath) [[likely]]
        {
            const simde__m128 oneMinusT = simde_mm_sub_ps(vOne, vT);
            const simde__m128 term1 = simde_mm_mul_ps(oneMinusT, vStart);
            return simde_mm_add_ps(simde_mm_mul_ps(vT, vEnd), term1);
        }

        return InterpolateVecSlowFTZ(ctx, vT, vOne, vStart, vEnd);
    }

    [[gnu::noinline]] simde__m128 ComputeHitRayPointSlowFTZ(
        PPCContext& ctx, simde__m128 v0, simde__m128 vOne, simde__m128 v11, simde__m128 v10,
        simde__m128 v12, simde__m128 vExtent, simde__m128 vOrigin) noexcept
    {
        ctx.fpscr.enableFlushModeUnconditional();
        const simde__m128 oneMinusT = simde_mm_sub_ps(vOne, v0);
        const simde__m128 lerp = simde_mm_add_ps(simde_mm_mul_ps(v0, v10), simde_mm_mul_ps(oneMinusT, v11));
        const simde__m128 diff = simde_mm_sub_ps(lerp, v12);
        const simde__m128 scaled = simde_mm_mul_ps(diff, vExtent);
        const simde__m128 res = simde_mm_sub_ps(scaled, vOrigin);
        ctx.fpscr.disableFlushModeUnconditional();
        return res;
    }

    inline simde__m128 ComputeHitRayPointWithFTZ(
        PPCContext& ctx, uint8_t* base, simde__m128i swapMask,
        float hitFraction, simde__m128 vOne, uint32_t r24, uint32_t r30) noexcept
    {
        const uint32_t hitInfoAddr = PPC_LOAD_U32(r24 + 44U);
        const uint32_t rayEndAddr = PPC_LOAD_U32(r24 + 16U) + 16U;
        const simde__m128 v0 = simde_mm_set1_ps(hitFraction);
        const simde__m128 v11 = LoadAlignedGuestVecPS(base, hitInfoAddr, swapMask);
        const simde__m128 v10 = LoadAlignedGuestVecPS(base, hitInfoAddr + 16U, swapMask);
        const simde__m128 v12 = LoadAlignedGuestVecPS(base, rayEndAddr, swapMask);
        const simde__m128 vExtent = simde_mm_set1_ps(LoadGuestF32(base, r30 + 40U));
        const simde__m128 vOrigin = LoadAlignedGuestVecPS(base, r30, swapMask);

        const bool fastPath = AllLanesSafeNoDenorm(v0) && AllLanesSafeNoDenorm(vOne)
            && AllLanesSafeNoDenorm(v11) && AllLanesSafeNoDenorm(v10)
            && AllLanesSafeNoDenorm(v12) && AllLanesSafeNoDenorm(vExtent) && AllLanesSafeNoDenorm(vOrigin);
        if (fastPath) [[likely]]
        {
            const simde__m128 oneMinusT = simde_mm_sub_ps(vOne, v0);
            const simde__m128 lerp = simde_mm_add_ps(simde_mm_mul_ps(v0, v10), simde_mm_mul_ps(oneMinusT, v11));
            const simde__m128 diff = simde_mm_sub_ps(lerp, v12);
            const simde__m128 scaled = simde_mm_mul_ps(diff, vExtent);
            return simde_mm_sub_ps(scaled, vOrigin);
        }

        return ComputeHitRayPointSlowFTZ(ctx, v0, vOne, v11, v10, v12, vExtent, vOrigin);
    }

    [[gnu::noinline]] void RescaleMoppVectorsSlowFTZ(
        PPCContext& ctx, simde__m128 vRay0, simde__m128 vRay1, simde__m128 vOrigin, simde__m128 vExtents,
        simde__m128 vOffset, simde__m128 vScale,
        simde__m128& outRay0, simde__m128& outRay1, simde__m128& outOrigin, simde__m128& outExtents) noexcept
    {
        ctx.fpscr.enableFlushModeUnconditional();
        outRay0 = simde_mm_mul_ps(simde_mm_sub_ps(vRay0, vOffset), vScale);
        outRay1 = simde_mm_mul_ps(simde_mm_sub_ps(vRay1, vOffset), vScale);
        outOrigin = simde_mm_mul_ps(simde_mm_add_ps(vOrigin, vOffset), vScale);
        outExtents = simde_mm_mul_ps(vScale, vExtents);
        ctx.fpscr.disableFlushModeUnconditional();
    }

    struct MoppConstants
    {
        simde__m128i swapMask;
        simde__m128 vOne;
        float fZero; // r8+3544 (0.0f)
        float fOne;  // r9+14088 (1.0f)
        float fTwo;  // r10+5024 (2.0f)
    };

    inline uint32_t CopyStateToFrameIfNeeded(uint8_t* base, simde__m128i swapMask, uint32_t sp, uint32_t r30) noexcept
    {
        const uint32_t localState = sp + 96U;
        if (r30 == localState)
            return localState;

        StoreAlignedGuestVecPS(base, localState, LoadAlignedGuestVecPS(base, r30, swapMask), swapMask);
        StoreAlignedGuestVecPS(base, localState + 16U, LoadAlignedGuestVecPS(base, r30 + 16U, swapMask), swapMask);
        PPC_STORE_U32(sp + 128U, PPC_LOAD_U32(r30 + 32U));
        PPC_STORE_U32(sp + 132U, PPC_LOAD_U32(r30 + 36U));
        PPC_STORE_U32(sp + 136U, PPC_LOAD_U32(r30 + 40U));
        PPC_STORE_U32(sp + 140U, PPC_LOAD_U32(r30 + 44U));
        PPC_STORE_U32(sp + 144U, PPC_LOAD_U32(r30 + 48U));
        return localState;
    }

    void ExecuteMopp(
        PPCContext& ctx,
        uint8_t* base,
        const MoppConstants& k,
        uint32_t prevSp,
        uint32_t r24,
        uint32_t r30,
        uint32_t r31,
        uint32_t r29)
    {
        const uint32_t sp = prevSp - kMoppStackFrameSize;
        PPC_STORE_U32(sp, prevSp);

        for (;;)
        {
            const uint8_t opcode = PPC_LOAD_U8(r31);
            int32_t r27 = 999;

            if (opcode == 0U)
                return;

            // Terminal / leaf hit-callback range: opcodes 48..83 (loc_82885368 / 5308..536C).
            if (opcode >= 48U && opcode <= 83U)
            {
                uint32_t primOffset = 0U;
                if (opcode < 80U)
                {
                    primOffset = uint32_t(opcode - 48U);
                }
                else
                {
                    switch (opcode)
                    {
                    case 80U:
                        primOffset = PPC_LOAD_U8(r31 + 1U);
                        break;
                    case 81U:
                        primOffset = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 8) | uint32_t(PPC_LOAD_U8(r31 + 2U));
                        break;
                    case 82U:
                        primOffset = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 16)
                            | (uint32_t(PPC_LOAD_U8(r31 + 2U)) << 8)
                            | uint32_t(PPC_LOAD_U8(r31 + 3U));
                        break;
                    case 83U:
                        primOffset = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 24)
                            | (uint32_t(PPC_LOAD_U8(r31 + 2U)) << 16)
                            | (uint32_t(PPC_LOAD_U8(r31 + 3U)) << 8)
                            | uint32_t(PPC_LOAD_U8(r31 + 4U));
                        break;
                    }
                }

                const uint32_t leafId = PPC_LOAD_U32(r30 + 44U) + primOffset;
                const uint32_t r11Info = PPC_LOAD_U32(r24 + 44U);
                const uint32_t r10Obj = PPC_LOAD_U32(r11Info + 56U);
                const uint32_t r5 = PPC_LOAD_U32(r11Info + 48U);
                const uint32_t r6 = PPC_LOAD_U32(r11Info + 52U);
                const uint32_t r30Child = PPC_LOAD_U32(PPC_LOAD_U32(r10Obj) + 12U);
                const uint32_t fn1 = PPC_LOAD_U32(PPC_LOAD_U32(PPC_LOAD_U32(r5 + 4U)));

                ctx.r1.u64 = sp;
                ctx.r3.u64 = sp + 80U;
                ctx.r4.u64 = PPC_LOAD_U32(r5 + 4U);
                ctx.r5.u64 = r5;
                ctx.r6.u64 = r6;
                ctx.r7.u64 = r10Obj;
                ctx.r8.u64 = r30Child;
                ctx.r9.u64 = leafId;
                ctx.r10.u64 = r10Obj;
                ctx.r24.u64 = r24;
                ctx.r29.u64 = r29;
                ctx.r30.u64 = r30Child;
                ctx.r31.u64 = leafId;
                ctx.lr = 0x828853B0ULL;
                PPC_CALL_INDIRECT_FUNC(fn1);
                ctx.fpscr.disableFlushMode();

                if (PPC_LOAD_U8(ctx.r3.u32) == 0U)
                    return;

                const uint32_t fn2 = PPC_LOAD_U32(PPC_LOAD_U32(r30Child) + 40U);
                ctx.r1.u64 = sp;
                ctx.r3.u64 = r30Child;
                ctx.r4.u64 = leafId;
                ctx.r5.u64 = sp + 592U;
                ctx.r30.u64 = r30Child;
                ctx.r31.u64 = leafId;
                ctx.lr = 0x828853E8ULL;
                PPC_CALL_INDIRECT_FUNC(fn2);

                const uint32_t hitObj = ctx.r3.u32;
                const uint32_t r11Info2 = PPC_LOAD_U32(r24 + 44U);
                const uint32_t r10Obj2 = PPC_LOAD_U32(r11Info2 + 56U);
                PPC_STORE_U32(sp + 284U, r10Obj2);
                PPC_STORE_U32(sp + 272U, hitObj);
                PPC_STORE_U32(sp + 276U, leafId);
                PPC_STORE_U32(sp + 280U, PPC_LOAD_U32(r10Obj2 + 8U));

                const uint32_t fn3 = PPC_LOAD_U32(PPC_LOAD_U32(hitObj) + 8U);
                ctx.r1.u64 = sp;
                ctx.r3.u64 = hitObj;
                ctx.r31.u64 = leafId;
                ctx.lr = 0x82885414ULL;
                PPC_CALL_INDIRECT_FUNC(fn3);

                const uint32_t filterPtr = ctx.r3.u32;
                const uint32_t r11Info3 = PPC_LOAD_U32(r24 + 44U);
                const uint32_t r9Idx = (PPC_LOAD_U32(r24 + 24U) << 5);
                const uint32_t r5b = PPC_LOAD_U32(r11Info3 + 48U);
                const uint32_t vtableBase = PPC_LOAD_U32(r5b);
                const uint8_t filterByte = PPC_LOAD_U8(r9Idx + vtableBase + filterPtr + 400U);
                const int32_t slotOffset = (int32_t(filterByte) + 123) * 20;
                const uint32_t fn4 = PPC_LOAD_U32(uint32_t(int32_t(vtableBase) + slotOffset));

                ctx.r1.u64 = sp;
                ctx.r3.u64 = PPC_LOAD_U32(r11Info3 + 52U);
                ctx.r4.u64 = sp + 272U;
                ctx.r5.u64 = r5b;
                ctx.r6.u64 = PPC_LOAD_U32(r24 + 36U);
                ctx.r7.u64 = PPC_LOAD_U32(r24 + 40U);
                ctx.r9.u64 = r9Idx + vtableBase;
                ctx.r10.u64 = uint32_t(slotOffset);
                ctx.r11.u64 = fn4;
                ctx.lr = 0x8288545CULL;
                PPC_CALL_INDIRECT_FUNC(fn4);
                ctx.fpscr.disableFlushMode();

                const uint32_t rayHitPtr = PPC_LOAD_U32(r24 + 36U);
                PPC_STORE_U32(r24 + 28U, PPC_LOAD_U32(rayHitPtr + 4U));
                return;
            }

            // Rescale node: opcodes 1..4 (loc_82884F58).
            if (opcode >= 1U && opcode <= 4U)
            {
                const float b1 = float(int32_t(PPC_LOAD_U8(r31 + 1U)));
                const float b2 = float(int32_t(PPC_LOAD_U8(r31 + 2U)));
                const float b3 = float(int32_t(PPC_LOAD_U8(r31 + 3U)));
                const float scale = float(int32_t(1U << opcode));

                const simde__m128 vOffset = simde_mm_set_ps(b1, b2, b3, k.fZero);
                const simde__m128 vScale = simde_mm_set1_ps(scale);
                const simde__m128 vRay0 = LoadAlignedGuestVecPS(base, r29, k.swapMask);
                const simde__m128 vRay1 = LoadAlignedGuestVecPS(base, r29 + 16U, k.swapMask);
                const simde__m128 vOrigin = LoadAlignedGuestVecPS(base, r30, k.swapMask);
                const simde__m128 vExtents = LoadAlignedGuestVecPS(base, r30 + 16U, k.swapMask);

                const bool fastVec = AllLanesSafeNoDenorm(vOffset) && AllLanesSafeNoDenorm(vScale)
                    && AllLanesSafeNoDenorm(vRay0) && AllLanesSafeNoDenorm(vRay1)
                    && AllLanesSafeNoDenorm(vOrigin) && AllLanesSafeNoDenorm(vExtents);

                simde__m128 outRay0, outRay1, outOrigin, outExtents;
                if (fastVec) [[likely]]
                {
                    outRay0 = simde_mm_mul_ps(simde_mm_sub_ps(vRay0, vOffset), vScale);
                    outRay1 = simde_mm_mul_ps(simde_mm_sub_ps(vRay1, vOffset), vScale);
                    outOrigin = simde_mm_mul_ps(simde_mm_add_ps(vOrigin, vOffset), vScale);
                    outExtents = simde_mm_mul_ps(vScale, vExtents);
                }
                else [[unlikely]]
                {
                    RescaleMoppVectorsSlowFTZ(ctx, vRay0, vRay1, vOrigin, vExtents, vOffset, vScale,
                        outRay0, outRay1, outOrigin, outExtents);
                }

                StoreAlignedGuestVecPS(base, r29, outRay0, k.swapMask);
                StoreAlignedGuestVecPS(base, r29 + 16U, outRay1, k.swapMask);
                StoreAlignedGuestVecPS(base, sp + 96U, outOrigin, k.swapMask);
                StoreAlignedGuestVecPS(base, sp + 112U, outExtents, k.swapMask);

                PPC_STORE_U32(sp + 132U, PPC_LOAD_U32(r30 + 36U) + uint32_t(opcode));
                StoreGuestF32(base, sp + 136U, float(double(LoadGuestF32(base, r30 + 40U)) * double(scale)));
                StoreGuestF32(base, sp + 128U, float(double(LoadGuestF32(base, r30 + 32U)) * double(scale)));
                PPC_STORE_U32(sp + 144U, PPC_LOAD_U32(r30 + 48U));
                PPC_STORE_U32(sp + 140U, PPC_LOAD_U32(r30 + 44U));

                r30 = sp + 96U;
                r31 += 4U;
                continue;
            }

            // Relative jump opcodes 5..7.
            if (opcode == 5U)
            {
                r31 += 2U + uint32_t(PPC_LOAD_U8(r31 + 1U));
                continue;
            }
            if (opcode == 6U)
            {
                const uint32_t off = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 8) | uint32_t(PPC_LOAD_U8(r31 + 2U));
                r31 += 3U + off;
                continue;
            }
            if (opcode == 7U)
            {
                const uint32_t off = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 16)
                    | (uint32_t(PPC_LOAD_U8(r31 + 2U)) << 8)
                    | uint32_t(PPC_LOAD_U8(r31 + 3U));
                r31 += 4U + off;
                continue;
            }

            // Primitive-offset / property opcodes 9..11 and 96..107.
            if (opcode == 9U)
            {
                const uint32_t add = PPC_LOAD_U8(r31 + 1U);
                r30 = CopyStateToFrameIfNeeded(base, k.swapMask, sp, r30);
                PPC_STORE_U32(sp + 140U, PPC_LOAD_U32(sp + 140U) + add);
                r31 += 2U;
                continue;
            }
            if (opcode == 10U)
            {
                const uint32_t add = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 8) | uint32_t(PPC_LOAD_U8(r31 + 2U));
                r30 = CopyStateToFrameIfNeeded(base, k.swapMask, sp, r30);
                PPC_STORE_U32(sp + 140U, PPC_LOAD_U32(sp + 140U) + add);
                r31 += 3U;
                continue;
            }
            if (opcode == 11U)
            {
                const uint32_t val = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 24)
                    | (uint32_t(PPC_LOAD_U8(r31 + 2U)) << 16)
                    | (uint32_t(PPC_LOAD_U8(r31 + 3U)) << 8)
                    | uint32_t(PPC_LOAD_U8(r31 + 4U));
                r30 = CopyStateToFrameIfNeeded(base, k.swapMask, sp, r30);
                PPC_STORE_U32(sp + 140U, val);
                r31 += 5U;
                continue;
            }
            if (opcode >= 96U && opcode <= 107U)
            {
                uint32_t slot = 0U;
                uint32_t val = 0U;
                uint32_t adv = 0U;
                if (opcode <= 99U)
                {
                    slot = uint32_t(opcode - 96U);
                    val = PPC_LOAD_U8(r31 + 1U);
                    adv = 2U;
                }
                else if (opcode <= 103U)
                {
                    slot = uint32_t(opcode - 100U);
                    val = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 8) | uint32_t(PPC_LOAD_U8(r31 + 2U));
                    adv = 3U;
                }
                else
                {
                    slot = uint32_t(opcode - 104U);
                    val = (uint32_t(PPC_LOAD_U8(r31 + 1U)) << 24)
                        | (uint32_t(PPC_LOAD_U8(r31 + 2U)) << 16)
                        | (uint32_t(PPC_LOAD_U8(r31 + 3U)) << 8)
                        | uint32_t(PPC_LOAD_U8(r31 + 4U));
                    adv = 5U;
                }
                PPC_STORE_U32(sp + 144U + slot * 4U, val);
                if (r30 != sp + 96U)
                {
                    StoreAlignedGuestVecPS(base, sp + 96U, LoadAlignedGuestVecPS(base, r30, k.swapMask), k.swapMask);
                    StoreAlignedGuestVecPS(base, sp + 112U, LoadAlignedGuestVecPS(base, r30 + 16U, k.swapMask), k.swapMask);
                    PPC_STORE_U32(sp + 128U, PPC_LOAD_U32(r30 + 32U));
                    PPC_STORE_U32(sp + 132U, PPC_LOAD_U32(r30 + 36U));
                    PPC_STORE_U32(sp + 136U, PPC_LOAD_U32(r30 + 40U));
                    PPC_STORE_U32(sp + 140U, PPC_LOAD_U32(r30 + 44U));
                    r30 = sp + 96U;
                }
                r31 += adv;
                continue;
            }

            // Terminal AABB slab tests: opcodes 38..43 (loc_82884DA4 / 4CF8 -> 4DEC).
            if (opcode >= 38U && opcode <= 43U)
            {
                int32_t axis;
                float slabLo, slabHi;
                if (opcode <= 40U)
                {
                    axis = int32_t(opcode) - 38;
                    const float c1 = float(int32_t(PPC_LOAD_U8(r31 + 1U)));
                    const float c2 = float(int32_t(PPC_LOAD_U8(r31 + 2U)));
                    r31 += 3U;
                    const float ext = LoadGuestF32(base, r30 + uint32_t((axis + 4) * 4));
                    slabLo = float(double(c1) - double(ext));
                    slabHi = float(double(c2) + double(ext));
                }
                else
                {
                    axis = int32_t(opcode) - 41;
                    const int32_t s1 = (int32_t(PPC_LOAD_U8(r31 + 1U)) << 16)
                        | (int32_t(PPC_LOAD_U8(r31 + 2U)) << 8)
                        | int32_t(PPC_LOAD_U8(r31 + 3U));
                    const int32_t s2 = (int32_t(PPC_LOAD_U8(r31 + 4U)) << 16)
                        | (int32_t(PPC_LOAD_U8(r31 + 5U)) << 8)
                        | int32_t(PPC_LOAD_U8(r31 + 6U));
                    r31 += 7U;
                    const float qExt = LoadGuestF32(base, r24 + 20U);
                    const float r30Scale = LoadGuestF32(base, r30 + 40U);
                    const float ori = LoadGuestF32(base, r30 + uint32_t(axis * 4));
                    const float ext = LoadGuestF32(base, r30 + uint32_t((axis + 4) * 4));
                    const float m1 = float(double(float(s1)) * double(qExt));
                    const float m2 = float(double(float(s2)) * double(qExt));
                    const float b1 = float(double(m1) * double(r30Scale) - double(ori));
                    const float b2 = float(double(m2) * double(r30Scale) - double(ori));
                    slabLo = float(double(b1) - double(ext));
                    slabHi = float(double(b2) + double(ext));
                }

                const float f11 = LoadGuestF32(base, r29 + uint32_t(axis * 4));
                const float f12 = LoadGuestF32(base, r29 + uint32_t((axis + 4) * 4));

                uint32_t reversed = 0U;
                if (f11 < f12)
                {
                    if (f12 < slabLo || f11 > slabHi)
                        return;
                    reversed = 0U;
                }
                else
                {
                    if (f11 < slabLo || f12 > slabHi)
                        return;
                    reversed = 1U;
                }

                const float f13Hi = float(double(f11) - double(slabHi));
                const float f0Hi = float(double(f12) - double(slabHi));
                const uint64_t r7a = PPC_LOAD_U64(r29);
                const uint64_t r5a = PPC_LOAD_U64(r29 + 8U);
                const uint64_t r6a = PPC_LOAD_U64(r29 + 16U);
                const uint64_t r11a = PPC_LOAD_U64(r29 + 24U);
                PPC_STORE_U64(sp + 512U, r7a);
                PPC_STORE_U64(sp + 520U, r5a);
                PPC_STORE_U64(sp + 160U, r6a);
                PPC_STORE_U64(sp + 168U, r11a);
                const simde__m128 v12Start = LoadAlignedGuestVecPS(base, sp + 512U, k.swapMask);
                const simde__m128 v11End = LoadAlignedGuestVecPS(base, sp + 160U, k.swapMask);

                const float prodHi = float(double(f0Hi) * double(f13Hi));
                if (prodHi < k.fZero)
                {
                    const float tHi = float(double(f13Hi) / double(float(double(f13Hi) - double(f0Hi))));
                    const simde__m128 clipped = InterpolateVecWithFTZ(ctx, tHi, k.vOne, v12Start, v11End);
                    const uint32_t dstAddr = reversed ? r29 : (r29 + 16U);
                    StoreAlignedGuestVecPS(base, dstAddr, clipped, k.swapMask);
                }

                const float f0Lo = float(double(f11) - double(slabLo));
                const float f13Lo = float(double(f12) - double(slabLo));
                const float prodLo = float(double(f13Lo) * double(f0Lo));
                if (prodLo < k.fZero)
                {
                    const float tLo = float(double(f0Lo) / double(float(double(f0Lo) - double(f13Lo))));
                    const simde__m128 clipped = InterpolateVecWithFTZ(ctx, tLo, k.vOne, v12Start, v11End);
                    const uint32_t dstAddr = reversed ? (r29 + 16U) : r29;
                    StoreAlignedGuestVecPS(base, dstAddr, clipped, k.swapMask);
                }
                continue;
            }

            // Binary split nodes: opcodes 16..28 and 32..37.
            float f0 = 0.0f;
            float f13 = 0.0f;
            float f31 = 0.0f;
            float f30 = 0.0f;
            uint32_t r11Next = 0U;
            uint32_t r25Off = 0U;
            uint32_t r26Off = 0U;
            bool handledSplit = true;

            if (opcode >= 16U && opcode <= 28U)
            {
                const float b1 = float(int32_t(PPC_LOAD_U8(r31 + 1U)));
                const float b2 = float(int32_t(PPC_LOAD_U8(r31 + 2U)));
                r26Off = PPC_LOAD_U8(r31 + 3U);
                r25Off = 0U;
                r11Next = r31 + 4U;

                const float rx0 = LoadGuestF32(base, r29);
                const float ry0 = LoadGuestF32(base, r29 + 4U);
                const float rz0 = LoadGuestF32(base, r29 + 8U);
                const float rx1 = LoadGuestF32(base, r29 + 16U);
                const float ry1 = LoadGuestF32(base, r29 + 20U);
                const float rz1 = LoadGuestF32(base, r29 + 24U);

                if (opcode <= 18U)
                {
                    r27 = int32_t(opcode) - 16;
                    f0 = LoadGuestF32(base, r29 + uint32_t(r27 * 4));
                    f13 = LoadGuestF32(base, r29 + uint32_t((r27 + 4) * 4));
                    const float f12 = LoadGuestF32(base, r30 + uint32_t((r27 + 4) * 4));
                    f31 = float(double(b2) - double(f12));
                    f30 = float(double(b1) + double(f12));
                }
                else if (opcode <= 24U)
                {
                    const float ex = LoadGuestF32(base, r30 + 16U);
                    const float ey = LoadGuestF32(base, r30 + 20U);
                    const float ez = LoadGuestF32(base, r30 + 24U);
                    const float b1x2 = float(int32_t(PPC_LOAD_U8(r31 + 1U) << 1));
                    const float b2x2 = float(int32_t(PPC_LOAD_U8(r31 + 2U) << 1));
                    const float b1x2_m = float(int32_t(PPC_LOAD_U8(r31 + 1U) << 1) - 255);
                    const float b2x2_m = float(int32_t(PPC_LOAD_U8(r31 + 2U) << 1) - 255);

                    float sumExt = 0.0f;
                    float cf10 = 0.0f;
                    float cf11 = 0.0f;
                    switch (opcode)
                    {
                    case 19U:
                        sumExt = float(double(ez) + double(ey));
                        f0 = float(double(rz0) + double(ry0));
                        f13 = float(double(rz1) + double(ry1));
                        cf11 = b2x2;
                        cf10 = b1x2;
                        break;
                    case 20U:
                        sumExt = float(double(ez) + double(ey));
                        f0 = float(double(ry0) - double(rz0));
                        f13 = float(double(ry1) - double(rz1));
                        cf11 = b2x2_m;
                        cf10 = b1x2_m;
                        break;
                    case 21U:
                        sumExt = float(double(ez) + double(ex));
                        f0 = float(double(rz0) + double(rx0));
                        f13 = float(double(rz1) + double(rx1));
                        cf11 = b2x2;
                        cf10 = b1x2;
                        break;
                    case 22U:
                        sumExt = float(double(ez) + double(ex));
                        f0 = float(double(rx0) - double(rz0));
                        f13 = float(double(rx1) - double(rz1));
                        cf11 = b2x2_m;
                        cf10 = b1x2_m;
                        break;
                    case 23U:
                        sumExt = float(double(ey) + double(ex));
                        f0 = float(double(ry0) + double(rx0));
                        f13 = float(double(ry1) + double(rx1));
                        cf11 = b2x2;
                        cf10 = b1x2;
                        break;
                    case 24U:
                        sumExt = float(double(ey) + double(ex));
                        f0 = float(double(rx0) - double(ry0));
                        f13 = float(double(rx1) - double(ry1));
                        cf11 = b2x2_m;
                        cf10 = b1x2_m;
                        break;
                    }
                    const float f12 = float(double(sumExt) * double(k.fTwo));
                    f31 = float(double(cf11) - double(f12));
                    f30 = float(double(cf10) + double(f12));
                }
                else
                {
                    const float f12 = LoadGuestF32(base, r30 + 32U);
                    const int32_t rawB1 = int32_t(PPC_LOAD_U8(r31 + 1U));
                    const int32_t rawB2 = int32_t(PPC_LOAD_U8(r31 + 2U));
                    float cf10 = 0.0f;
                    float cf11 = 0.0f;
                    if (opcode == 25U)
                    {
                        f0 = float(double(float(double(rz0) + double(ry0))) + double(rx0));
                        f13 = float(double(float(double(rz1) + double(ry1))) + double(rx1));
                        cf11 = float(rawB2 * 3);
                        cf10 = float(rawB1 * 3);
                    }
                    else if (opcode == 26U)
                    {
                        f0 = float(double(float(double(ry0) + double(rx0))) - double(rz0));
                        f13 = float(double(float(double(ry1) + double(rx1))) - double(rz1));
                        cf11 = float((rawB2 - 85) * 3);
                        cf10 = float((rawB1 - 85) * 3);
                    }
                    else if (opcode == 27U)
                    {
                        f0 = float(double(float(double(rx0) - double(ry0))) + double(rz0));
                        f13 = float(double(float(double(rx1) - double(ry1))) + double(rz1));
                        cf11 = float((rawB2 - 85) * 3);
                        cf10 = float((rawB1 - 85) * 3);
                    }
                    else // opcode == 28U
                    {
                        f0 = float(double(float(double(rx0) - double(ry0))) - double(rz0));
                        f13 = float(double(float(double(rx1) - double(ry1))) - double(rz1));
                        cf11 = float((rawB2 - 170) * 3);
                        cf10 = float((rawB1 - 170) * 3);
                    }
                    f31 = float(double(cf11) - double(f12));
                    f30 = float(double(cf10) + double(f12));
                }
            }
            else if (opcode >= 32U && opcode <= 34U)
            {
                r27 = int32_t(opcode) - 32;
                const float fb = float(int32_t(PPC_LOAD_U8(r31 + 1U)));
                f0 = LoadGuestF32(base, r29 + uint32_t(r27 * 4));
                f13 = LoadGuestF32(base, r29 + uint32_t((r27 + 4) * 4));
                const float f12 = LoadGuestF32(base, r30 + uint32_t((r27 + 4) * 4));
                const float f10 = float(double(fb) + double(k.fOne));
                f31 = float(double(fb) - double(f12));
                f30 = float(double(f12) + double(f10));
                r26Off = PPC_LOAD_U8(r31 + 2U);
                r25Off = 0U;
                r11Next = r31 + 3U;
            }
            else if (opcode >= 35U && opcode <= 37U)
            {
                r27 = int32_t(opcode) - 35;
                const float fb1 = float(int32_t(PPC_LOAD_U8(r31 + 1U)));
                const float fb2 = float(int32_t(PPC_LOAD_U8(r31 + 2U)));
                f0 = LoadGuestF32(base, r29 + uint32_t(r27 * 4));
                f13 = LoadGuestF32(base, r29 + uint32_t((r27 + 4) * 4));
                const float f12 = LoadGuestF32(base, r30 + uint32_t((r27 + 4) * 4));
                f31 = float(double(fb2) - double(f12));
                f30 = float(double(fb1) + double(f12));
                r25Off = (uint32_t(PPC_LOAD_U8(r31 + 3U)) << 8) | uint32_t(PPC_LOAD_U8(r31 + 4U));
                r26Off = (uint32_t(PPC_LOAD_U8(r31 + 5U)) << 8) | uint32_t(PPC_LOAD_U8(r31 + 6U));
                r11Next = r31 + 7U;
            }
            else
            {
                handledSplit = false;
            }

            if (!handledSplit)
            {
                // Invalid / unknown MOPP opcode error path (loc_828852A8): opcodes 8, 12..15, 29..31, 44..47, 84..95, >107.
                PPC_STORE_U8(sp + 80U, 1U);
                ctx.r1.u64 = sp;
                ctx.r3.u64 = sp + 440U;
                ctx.r4.u64 = sp + 592U;
                ctx.r5.u64 = 512U;
                ctx.r6.u64 = PPC_LOAD_U8(sp + 80U);
                ctx.r19.u64 = uint32_t(-2099970048);
                ctx.r20.u64 = uint32_t(-2113404928 - 2264);
                ctx.r21.u64 = uint32_t(-2113404928 - 2116);
                ctx.r22.u64 = 1U;
                ctx.r24.u64 = r24;
                ctx.r27.u64 = 999U;
                ctx.r29.u64 = r29;
                ctx.r30.u64 = r30;
                ctx.r31.u64 = r31;
                ctx.lr = 0x828852C4ULL;
                sub_8282C960(ctx, base);

                ctx.r3.u64 = sp + 440U;
                ctx.r4.u64 = ctx.r20.u64;
                ctx.lr = 0x828852D0ULL;
                sub_8282C818(ctx, base);

                const uint32_t errObj = PPC_LOAD_U32(ctx.r19.u32 + 12996U);
                const uint32_t errFn = PPC_LOAD_U32(PPC_LOAD_U32(errObj) + 8U);
                ctx.r3.u64 = errObj;
                ctx.r4.u64 = 3U;
                ctx.r5.u64 = uint32_t(311951360) | 65245U;
                ctx.r6.u64 = sp + 592U;
                ctx.r7.u64 = ctx.r21.u64;
                ctx.r8.u64 = 455U;
                ctx.lr = 0x828852FCULL;
                PPC_CALL_INDIRECT_FUNC(errFn);

                ctx.r3.u64 = sp + 440U;
                ctx.lr = 0x82885304ULL;
                sub_8282C9E0(ctx, base);
                ctx.fpscr.disableFlushMode();
                continue;
            }

            // Shared split traversal logic (loc_82884A24).
            if (f13 < f31 && f0 < f31)
            {
                r31 = r25Off + r11Next;
                continue;
            }

            const uint32_t rightNode = r26Off + r11Next;
            if (f0 > f30 && f13 > f30)
            {
                r31 = rightNode;
                continue;
            }

            // Ray spans the overlap region: clip against both half-spaces and recurse on near child first.
            const simde__m128 vRayStart = LoadAlignedGuestVecPS(base, r29, k.swapMask);
            const simde__m128 vRayEnd = LoadAlignedGuestVecPS(base, r29 + 16U, k.swapMask);
            StoreAlignedGuestVecPS(base, sp + 240U, vRayStart, k.swapMask);
            StoreAlignedGuestVecPS(base, sp + 256U, vRayEnd, k.swapMask);

            const float f29 = float(double(f0) - double(f30));
            const float f28 = float(double(f13) - double(f30));
            const float f27 = float(double(f0) - double(f31));
            const float f26 = float(double(f13) - double(f31));

            if (f29 < f28)
            {
                // Direction points toward positive slab side: visit right child (f30) first, then left (f31).
                if (float(double(f28) * double(f29)) < k.fZero)
                {
                    const float t = float(double(f29) / double(float(double(f29) - double(f28))));
                    const simde__m128 clipped = InterpolateVecWithFTZ(ctx, t, k.vOne, vRayStart, vRayEnd);
                    StoreAlignedGuestVecPS(base, sp + 256U, clipped, k.swapMask);
                }

                ExecuteMopp(ctx, base, k, sp, r24, r30, rightNode + (r25Off - r26Off), sp + 240U);

                if (float(double(f26) * double(f27)) < k.fZero)
                {
                    const float t = float(double(f27) / double(float(double(f27) - double(f26))));
                    const simde__m128 v12 = LoadAlignedGuestVecPS(base, r29, k.swapMask);
                    const simde__m128 v11 = LoadAlignedGuestVecPS(base, r29 + 16U, k.swapMask);
                    const simde__m128 clipped = InterpolateVecWithFTZ(ctx, t, k.vOne, v12, v11);
                    StoreAlignedGuestVecPS(base, r29, clipped, k.swapMask);
                }

                const float newHit = LoadGuestF32(base, r24 + 28U);
                const float bestHit = LoadGuestF32(base, r24 + 32U);
                if (newHit < bestHit)
                {
                    StoreGuestF32(base, r24 + 32U, newHit);
                    const simde__m128 hitPt = ComputeHitRayPointWithFTZ(ctx, base, k.swapMask, newHit, k.vOne, r24, r30);
                    StoreAlignedGuestVecPS(base, r29 + 16U, hitPt, k.swapMask);
                    if (r27 < 3 && LoadGuestF32(base, r29 + 16U + uint32_t(r27 * 4)) < f31)
                        return;
                }

                r31 = rightNode;
                continue;
            }
            else
            {
                // Direction points toward negative slab side: visit left child (f31) first, then right (f30).
                if (float(double(f26) * double(f27)) < k.fZero)
                {
                    const float t = float(double(f27) / double(float(double(f27) - double(f26))));
                    const simde__m128 clipped = InterpolateVecWithFTZ(ctx, t, k.vOne, vRayStart, vRayEnd);
                    StoreAlignedGuestVecPS(base, sp + 256U, clipped, k.swapMask);
                }

                ExecuteMopp(ctx, base, k, sp, r24, r30, rightNode, sp + 240U);

                if (float(double(f28) * double(f29)) < k.fZero)
                {
                    const float t = float(double(f29) / double(float(double(f29) - double(f28))));
                    const simde__m128 v12 = LoadAlignedGuestVecPS(base, r29, k.swapMask);
                    const simde__m128 v11 = LoadAlignedGuestVecPS(base, r29 + 16U, k.swapMask);
                    const simde__m128 clipped = InterpolateVecWithFTZ(ctx, t, k.vOne, v12, v11);
                    StoreAlignedGuestVecPS(base, r29, clipped, k.swapMask);
                }

                const float newHit = LoadGuestF32(base, r24 + 28U);
                const float bestHit = LoadGuestF32(base, r24 + 32U);
                if (newHit < bestHit)
                {
                    StoreGuestF32(base, r24 + 32U, newHit);
                    const simde__m128 hitPt = ComputeHitRayPointWithFTZ(ctx, base, k.swapMask, newHit, k.vOne, r24, r30);
                    StoreAlignedGuestVecPS(base, r29 + 16U, hitPt, k.swapMask);
                    if (r27 < 3 && LoadGuestF32(base, r29 + 16U + uint32_t(r27 * 4)) > f30)
                        return;
                }

                r31 = rightNode + (r25Off - r26Off);
                continue;
            }
        }
    }
}

// Native C++/SIMDe replacement for Havok MOPP BVH raycast (sub_828844E8: 5.9-12.2% CPU on POCO F5).
// Eliminates per-node guest stack save/restore spills, int-to-float stack roundtrips, and scalar FPCR switches.
PPC_FUNC(sub_828844E8)
{
    if (!UseNativeHavokMopp() || ((ctx.r1.u32 & 0xFU) != 0U) || ((ctx.r6.u32 & 0xFU) != 0U)) [[unlikely]]
    {
        __imp__sub_828844E8(ctx, base);
        return;
    }

    const uint64_t savedR1 = ctx.r1.u64;
    const uint64_t savedLr = ctx.lr;
#ifndef PPC_CONFIG_NON_VOLATILE_AS_LOCAL
    const uint64_t savedR19 = ctx.r19.u64;
    const uint64_t savedR20 = ctx.r20.u64;
    const uint64_t savedR21 = ctx.r21.u64;
    const uint64_t savedR22 = ctx.r22.u64;
    const uint64_t savedR23 = ctx.r23.u64;
    const uint64_t savedR24 = ctx.r24.u64;
    const uint64_t savedR25 = ctx.r25.u64;
    const uint64_t savedR26 = ctx.r26.u64;
    const uint64_t savedR27 = ctx.r27.u64;
    const uint64_t savedR28 = ctx.r28.u64;
    const uint64_t savedR29 = ctx.r29.u64;
    const uint64_t savedR30 = ctx.r30.u64;
    const uint64_t savedR31 = ctx.r31.u64;
    const uint64_t savedF23 = ctx.f23.u64;
    const uint64_t savedF24 = ctx.f24.u64;
    const uint64_t savedF25 = ctx.f25.u64;
    const uint64_t savedF26 = ctx.f26.u64;
    const uint64_t savedF27 = ctx.f27.u64;
    const uint64_t savedF28 = ctx.f28.u64;
    const uint64_t savedF29 = ctx.f29.u64;
    const uint64_t savedF30 = ctx.f30.u64;
    const uint64_t savedF31 = ctx.f31.u64;
#endif

    ctx.fpscr.disableFlushMode();

    const simde__m128i swapMask = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(kGuestVectorByteSwap));
    const MoppConstants constants
    {
        swapMask,
        LoadAlignedGuestVecPS(base, kGuestAddrVecOne, swapMask),
        LoadGuestF32(base, kGuestAddrZeroFloat),
        LoadGuestF32(base, kGuestAddrOneFloat),
        LoadGuestF32(base, kGuestAddrTwoFloat),
    };

    ExecuteMopp(
        ctx,
        base,
        constants,
        ctx.r1.u32,
        ctx.r3.u32,
        ctx.r4.u32,
        ctx.r5.u32,
        ctx.r6.u32);

    ctx.fpscr.disableFlushMode();

    ctx.r1.u64 = savedR1;
    ctx.lr = savedLr;
#ifndef PPC_CONFIG_NON_VOLATILE_AS_LOCAL
    ctx.r19.u64 = savedR19;
    ctx.r20.u64 = savedR20;
    ctx.r21.u64 = savedR21;
    ctx.r22.u64 = savedR22;
    ctx.r23.u64 = savedR23;
    ctx.r24.u64 = savedR24;
    ctx.r25.u64 = savedR25;
    ctx.r26.u64 = savedR26;
    ctx.r27.u64 = savedR27;
    ctx.r28.u64 = savedR28;
    ctx.r29.u64 = savedR29;
    ctx.r30.u64 = savedR30;
    ctx.r31.u64 = savedR31;
    ctx.f23.u64 = savedF23;
    ctx.f24.u64 = savedF24;
    ctx.f25.u64 = savedF25;
    ctx.f26.u64 = savedF26;
    ctx.f27.u64 = savedF27;
    ctx.f28.u64 = savedF28;
    ctx.f29.u64 = savedF29;
    ctx.f30.u64 = savedF30;
    ctx.f31.u64 = savedF31;
#endif
}
