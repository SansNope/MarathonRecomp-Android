#include <stdafx.h>
#include <cpu/ppc_context.h>
#include <os/android/storage_android.h>
#include <os/logger.h>
#include <algorithm>
#include <cstring>

namespace
{
    // Guest static string addresses for zlib inflate_fast error messages.
    constexpr uint32_t kMsgInvalidDistanceTooFarBack = 0x82054D24U;
    constexpr uint32_t kMsgInvalidDistanceCode = 0x82054D0CU;
    constexpr uint32_t kMsgInvalidLiteralLengthCode = 0x82054CF0U;
    constexpr uint32_t kModeType = 11U;
    constexpr uint32_t kModeBad = 27U;

    bool UseNativeInflateFast()
    {
        static const bool s_enabled = []()
        {
            std::error_code error;
            const bool disabled = std::filesystem::exists(
                os::android::GetDataRoot() / "native_inflate_fast.disabled", error);
            LOGF("Native zlib inflate_fast hook {}.",
                disabled ? "disabled by native_inflate_fast.disabled" : "enabled (sub_826DD850)");
            return !disabled;
        }();
        return s_enabled;
    }

    inline uint32_t PpcSlw(uint32_t value, uint32_t shift) noexcept
    {
        return (shift & 0x20U) ? 0U : (value << (shift & 0x1FU));
    }

    inline uint32_t PpcSrw(uint32_t value, uint32_t shift) noexcept
    {
        return (shift & 0x20U) ? 0U : (value >> (shift & 0x1FU));
    }

    inline void CopyMatchBytes(uint8_t* dst, const uint8_t* src, uint32_t len, uint32_t dist) noexcept
    {
        if (dist >= len)
        {
            std::memcpy(dst, src, len);
        }
        else if (dist == 1U)
        {
            std::memset(dst, *src, len);
        }
        else
        {
            for (uint32_t i = 0; i < len; ++i)
                dst[i] = src[i];
        }
    }
}

// Native replacement for zlib 1.2.x inflate_fast (sub_826DD850: 10.9% overall / 12-32.6% load CPU).
// Preserves exact 32-bit guest z_stream and inflate_state side effects without PPC stack spills.
PPC_FUNC_IMPL(__imp__sub_826DD850);
PPC_FUNC(sub_826DD850)
{
    const uint32_t strm = ctx.r3.u32;
    const uint32_t start = ctx.r4.u32;

    if (!UseNativeInflateFast() || strm == 0U) [[unlikely]]
    {
        __imp__sub_826DD850(ctx, base);
        return;
    }

    const uint32_t state = PPC_LOAD_U32(strm + 28U);
    const uint32_t nextIn = PPC_LOAD_U32(strm + 0U);
    const uint32_t availIn = PPC_LOAD_U32(strm + 4U);
    const uint32_t nextOut = PPC_LOAD_U32(strm + 12U);
    const uint32_t availOut = PPC_LOAD_U32(strm + 16U);

    if (state == 0U || availIn < 6U || availOut < 258U ||
        uint64_t(nextIn) + availIn > 0x100000000ULL ||
        uint64_t(nextOut) + availOut > 0x100000000ULL) [[unlikely]]
    {
        __imp__sub_826DD850(ctx, base);
        return;
    }

    const uint32_t wsize = PPC_LOAD_U32(state + 40U);
    const uint32_t whave = PPC_LOAD_U32(state + 44U);
    const uint32_t wnext = PPC_LOAD_U32(state + 48U);
    const uint32_t windowAddr = PPC_LOAD_U32(state + 52U);

    if (whave != 0U && (windowAddr == 0U || uint64_t(windowAddr) + wsize > 0x100000000ULL)) [[unlikely]]
    {
        __imp__sub_826DD850(ctx, base);
        return;
    }

    const uint32_t lencodeAddr = PPC_LOAD_U32(state + 76U);
    const uint32_t distcodeAddr = PPC_LOAD_U32(state + 80U);
    const uint32_t lenbits = PPC_LOAD_U32(state + 84U);
    const uint32_t distbits = PPC_LOAD_U32(state + 88U);

    uint32_t hold = PPC_LOAD_U32(state + 56U);
    uint32_t bits = PPC_LOAD_U32(state + 60U);

    uint32_t inIdx = nextIn - 1U;
    const uint32_t lastIdx = inIdx + availIn - 5U;
    uint32_t outIdx = nextOut - 1U;
    const uint32_t begIdx = (availOut - start) + outIdx;
    const uint32_t endIdx = (outIdx + availOut) - 257U;

    const uint32_t lmask = PpcSlw(1U, lenbits) - 1U;
    const uint32_t dmask = PpcSlw(1U, distbits) - 1U;

    auto readCode = [base](uint32_t tableAddr, uint32_t index, uint32_t& op, uint32_t& cbits, uint32_t& val) noexcept
    {
        const uint32_t entry = PPC_LOAD_U32(tableAddr + ((index << 2) & 0xFFFFFFFCU));
        op = entry >> 24;
        cbits = (entry >> 16) & 0xFFU;
        val = entry & 0xFFFFU;
    };

    do
    {
        if (bits < 15U)
        {
            hold += PpcSlw(base[++inIdx], bits);
            bits += 8U;
            hold += PpcSlw(base[++inIdx], bits);
            bits += 8U;
        }

        uint32_t op = 0;
        uint32_t cbits = 0;
        uint32_t val = 0;
        readCode(lencodeAddr, hold & lmask, op, cbits, val);

    dolen:
        bits -= cbits;
        hold = PpcSrw(hold, cbits);

        if (op == 0U)
        {
            base[++outIdx] = static_cast<uint8_t>(val);
        }
        else if (op & 0x10U)
        {
            uint32_t len = val;
            op &= 0xFU;
            if (op != 0U)
            {
                if (bits < op)
                {
                    hold += PpcSlw(base[++inIdx], bits);
                    bits += 8U;
                }
                len += hold & (PpcSlw(1U, op) - 1U);
                bits -= op;
                hold = PpcSrw(hold, op);
            }

            if (bits < 15U)
            {
                hold += PpcSlw(base[++inIdx], bits);
                bits += 8U;
                hold += PpcSlw(base[++inIdx], bits);
                bits += 8U;
            }

            readCode(distcodeAddr, hold & dmask, op, cbits, val);

        dodist:
            bits -= cbits;
            hold = PpcSrw(hold, cbits);

            if (op & 0x10U)
            {
                uint32_t dist = val;
                op &= 0xFU;
                if (bits < op)
                {
                    hold += PpcSlw(base[++inIdx], bits);
                    bits += 8U;
                    if (bits < op)
                    {
                        hold += PpcSlw(base[++inIdx], bits);
                        bits += 8U;
                    }
                }
                dist += hold & (PpcSlw(1U, op) - 1U);
                bits -= op;
                hold = PpcSrw(hold, op);

                const uint32_t maxDist = outIdx - begIdx;
                if (dist > maxDist)
                {
                    const uint32_t back = dist - maxDist;
                    if (back > whave)
                    {
                        PPC_STORE_U32(strm + 24U, kMsgInvalidDistanceTooFarBack);
                        PPC_STORE_U32(state + 0U, kModeBad);
                        break;
                    }

                    const uint8_t* win = base + windowAddr;
                    if (wnext == 0U)
                    {
                        const uint32_t take = std::min(back, len);
                        std::memcpy(base + outIdx + 1U, win + (wsize - back), take);
                        outIdx += take;
                        len -= take;
                    }
                    else if (wnext < back)
                    {
                        const uint32_t tail = back - wnext;
                        const uint32_t take1 = std::min(tail, len);
                        std::memcpy(base + outIdx + 1U, win + (wsize - tail), take1);
                        outIdx += take1;
                        len -= take1;

                        if (len > 0U)
                        {
                            const uint32_t take2 = std::min(wnext, len);
                            std::memcpy(base + outIdx + 1U, win, take2);
                            outIdx += take2;
                            len -= take2;
                        }
                    }
                    else
                    {
                        const uint32_t take = std::min(back, len);
                        std::memcpy(base + outIdx + 1U, win + (wnext - back), take);
                        outIdx += take;
                        len -= take;
                    }

                    if (len > 0U)
                    {
                        uint8_t* dst = base + outIdx + 1U;
                        CopyMatchBytes(dst, dst - dist, len, dist);
                        outIdx += len;
                    }
                }
                else
                {
                    uint8_t* dst = base + outIdx + 1U;
                    CopyMatchBytes(dst, dst - dist, len, dist);
                    outIdx += len;
                }
            }
            else if ((op & 0x40U) == 0U)
            {
                const uint32_t subIndex = val + (hold & (PpcSlw(1U, op) - 1U));
                readCode(distcodeAddr, subIndex, op, cbits, val);
                goto dodist;
            }
            else
            {
                PPC_STORE_U32(strm + 24U, kMsgInvalidDistanceCode);
                PPC_STORE_U32(state + 0U, kModeBad);
                break;
            }
        }
        else if ((op & 0x40U) == 0U)
        {
            const uint32_t subIndex = val + (hold & (PpcSlw(1U, op) - 1U));
            readCode(lencodeAddr, subIndex, op, cbits, val);
            goto dolen;
        }
        else if (op & 0x20U)
        {
            PPC_STORE_U32(state + 0U, kModeType);
            break;
        }
        else
        {
            PPC_STORE_U32(strm + 24U, kMsgInvalidLiteralLengthCode);
            PPC_STORE_U32(state + 0U, kModeBad);
            break;
        }
    }
    while (inIdx < lastIdx && outIdx < endIdx);

    const uint32_t returnBytes = bits >> 3;
    inIdx -= returnBytes;
    bits -= returnBytes << 3;
    hold &= PpcSlw(1U, bits) - 1U;

    PPC_STORE_U32(strm + 0U, inIdx + 1U);
    PPC_STORE_U32(strm + 4U, (lastIdx - inIdx) + 5U);
    PPC_STORE_U32(strm + 12U, outIdx + 1U);
    PPC_STORE_U32(strm + 16U, (endIdx - outIdx) + 257U);
    PPC_STORE_U32(state + 56U, hold);
    PPC_STORE_U32(state + 60U, bits);
}
