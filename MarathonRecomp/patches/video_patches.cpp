#include <api/Marathon.h>
#include <gpu/video.h>
#include <kernel/memory.h>
#include <os/logger.h>
#include <patches/aspect_ratio_patches.h>
#include <user/config.h>
#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

const char* g_pBlockName{};

extern const char* g_surfaceCreationName;

void SetMSAALevel(PPCRegister& val)
{
    val.u32 = 0;
}

void BeginBlockGetName(PPCRegister& r3)
{
    g_pBlockName = (const char*)g_memory.Translate(r3.u32);

#if _DEBUG
    if (g_pBlockName)
        LOGFN_UTILITY("Block Begin: {}", g_pBlockName);
#endif
}

// Sonicteam::RenderAction::ReadBlock
PPC_FUNC_IMPL(__imp__sub_8260DF88);
PPC_FUNC(sub_8260DF88)
{
    // Resize must reload the script even when it has the same path.
    if (!Video::IsResizePending() && ctx.r4.u32 != 0)
    {
        const auto pFilePath = reinterpret_cast<stdx::string*>(base + ctx.r4.u32);

        // Don't process render script if it's the same one currently in use.
        if (Sonicteam::Globals::ms_pCurrentRenderScript && *pFilePath == *Sonicteam::Globals::ms_pCurrentRenderScript)
            return;
    }

    __imp__sub_8260DF88(ctx, base);
}

// EndBlock
PPC_FUNC_IMPL(__imp__sub_826078D8);
PPC_FUNC(sub_826078D8)
{
#if _DEBUG
    if (g_pBlockName)
        LOGFN_UTILITY("Block End: {}", g_pBlockName);
#endif

    g_pBlockName = nullptr;

    __imp__sub_826078D8(ctx, base);
}

float ReflectionScaleFactor(EReflectionResolution ref) {
    switch (ref) {
        case EReflectionResolution::Off:
        case EReflectionResolution::Eighth:
            return 0.5f;
        case EReflectionResolution::Quarter:
            return 1.0f;
        case EReflectionResolution::Half:
            return 2.0f;
        case EReflectionResolution::Full:
            return 4.0f;
        default:
            return 1.0f;
    }
}

#ifdef __ANDROID__
static bool LuaStringEquals(uint8_t* base, uint32_t value, std::string_view expected)
{
    constexpr uint32_t luaStringType = 4;
    if (PPC_LOAD_U32(value) != luaStringType)
        return false;

    const uint32_t string = PPC_LOAD_U32(value + 8);
    return string && PPC_LOAD_U32(string + 12) == expected.size() &&
        std::memcmp(base + string + 16, expected.data(), expected.size()) == 0;
}

static void DisableRenderReflection(uint8_t* base, uint32_t prototype)
{

    // Match the stock render_reflection.lub root. Its first two instructions
    // set EnableReflection = true, followed by the two function definitions.
    constexpr uint32_t loadTrueIntoR0 = 0x8002;
    constexpr uint32_t loadFalseIntoR0 = 0x0002;
    constexpr uint32_t setFirstGlobalFromR0 = 0x0007;
    constexpr uint32_t luaValueSize = 16;
    if (PPC_LOAD_U32(prototype + 40) != 3 || PPC_LOAD_U32(prototype + 44) != 7)
        return;

    const uint32_t constants = PPC_LOAD_U32(prototype + 8);
    const uint32_t code = PPC_LOAD_U32(prototype + 12);
    if (!constants || !code ||
        PPC_LOAD_U32(code) != loadTrueIntoR0 || PPC_LOAD_U32(code + 4) != setFirstGlobalFromR0)
        return;

    if (LuaStringEquals(base, constants, "EnableReflection") &&
        LuaStringEquals(base, constants + luaValueSize, "CreateReflectionTexture") &&
        LuaStringEquals(base, constants + 2 * luaValueSize, "RenderReflection"))
    {
        // Use the same branch as cutscenes: it keeps the neutral texture and
        // its bindings while skipping the reflected geometry and sky.
        PPC_STORE_U32(code, loadFalseIntoR0);
        LOG("[graphics] Real-time reflections disabled in render_reflection.");
    }
}

static void DisableRenderBloom(uint8_t* base, uint32_t prototype)
{
    struct BloomCalls
    {
        uint32_t instructionCount;
        uint32_t constantCount;
        uint32_t firstInstruction;
        uint32_t makeBloom;
        uint32_t applyBloom;
        std::array<uint32_t, 6> instructions;
    };

    // Build() in render_gamemode and render_previewmode: two complete calls,
    // each consisting of GETGLOBAL, MOVE (script argument), and CALL (no result).
    constexpr BloomCalls scripts[] = {
        { 155, 45, 67, 23, 24, { 0x30005C5, 0x4000000, 0x3010059, 0x3000605, 0x4000000, 0x3010059 } },
        { 102, 32, 72, 25, 26, { 0x1000645, 0x2000000, 0x1010059, 0x1000685, 0x2000000, 0x1010059 } },
    };

    // Each stock Build() is a direct child of its corresponding root chunk.
    // The guest loader sub_825E3718 stores the child Proto array and count here.
    constexpr uint32_t childPrototypesOffset = 0x10;
    constexpr uint32_t childPrototypeCountOffset = 0x34;
    const uint32_t children = PPC_LOAD_U32(prototype + childPrototypesOffset);
    const uint32_t childCount = PPC_LOAD_U32(prototype + childPrototypeCountOffset);
    if (!children || childCount > 8)
        return;

    for (uint32_t i = 0; i < childCount; ++i)
    {
        const uint32_t build = PPC_LOAD_U32(children + 4 * i);
        if (!build)
            continue;

        for (const auto& script : scripts)
        {
            if (PPC_LOAD_U32(build + 44) != script.instructionCount ||
                PPC_LOAD_U32(build + 40) != script.constantCount)
                continue;

            constexpr uint32_t luaValueSize = 16;
            const uint32_t constants = PPC_LOAD_U32(build + 8);
            const uint32_t code = PPC_LOAD_U32(build + 12);
            if (!constants || !code ||
                !LuaStringEquals(base, constants + luaValueSize * script.makeBloom, "MakeBloom") ||
                !LuaStringEquals(base, constants + luaValueSize * script.applyBloom, "ApplyBloom"))
                continue;

            const uint32_t calls = code + 4 * script.firstInstruction;
            bool matches = true;
            for (uint32_t index = 0; index < script.instructions.size(); ++index)
                matches &= PPC_LOAD_U32(calls + 4 * index) == script.instructions[index];
            if (!matches)
                continue;

            // Lua 5.0 JMP sBx=5: advance past the remaining five instructions.
            // Capture and subsequent postprocessing stay in the render graph.
            constexpr uint32_t skipBloomCalls = ((131071 + 5) << 6) | 20;
            PPC_STORE_U32(calls, skipBloomCalls);
            LOG("[graphics] Bloom disabled in render script.");
        }
    }
}

// Lua 5.0's binary chunk loader returns a Proto before the root chunk executes.
PPC_FUNC_IMPL(__imp__sub_825E3D80);
PPC_FUNC(sub_825E3D80)
{
    __imp__sub_825E3D80(ctx, base);

    const uint32_t prototype = ctx.r3.u32;
    if (!prototype)
        return;

    if (Config::GetEffectiveReflectionResolution() == EReflectionResolution::Off)
        DisableRenderReflection(base, prototype);
    if (Config::IsBloomDisabled())
        DisableRenderBloom(base, prototype);
}
#endif

void ConfigureAndroidShadowScript(PPCRegister& stack)
{
#ifdef __ANDROID__
    const uint32_t size = Config::GetShadowMapResolutionOverride();
    const bool limitObjects = Config::LimitObjectShadowCascades();
    if (!size && !limitObjects)
        return;

    // Same LuaSystem stack slot as upstream SetRenderConfig in ReadBlock.
    const auto slot = static_cast<const xpointer<void>*>(g_memory.Translate(stack.u32 + 0x54));
    auto* lua = slot->get();
    if (!lua)
        return;

    // LuaNode's vtable slots used by the upstream render configuration hook.
    const auto tableAddress = *static_cast<const be<uint32_t>*>(lua);
    const auto* vtable = static_cast<const be<uint32_t>*>(g_memory.Translate(tableAddress));
    constexpr uint32_t isNumberSlot = 0x30 / 4;
    constexpr uint32_t getRealSlot = 0x3C / 4;
    constexpr uint32_t setIntegerSlot = 0x38 / 4;
    const auto setNumber = [lua, vtable](const char* key, int value, bool clamp)
    {
        const guest_stack_var<stdx::string> name(key);
        if (!GuestToHostFunction<bool>(vtable[isNumberSlot].get(), lua, name->c_str()))
            return;
        if (clamp && GuestToHostFunction<double>(vtable[getRealSlot].get(), lua, name->c_str()) <= value)
            return;

        GuestToHostFunction<void>(vtable[setIntegerSlot].get(), lua, name->c_str(), value);
        LOGF("[graphics] Render script {} = {}.", key, value);
    };

    if (size)
        setNumber("CSMTextureSize", static_cast<int>(size), false);
    if (limitObjects)
        setNumber("GenerateCSMObjects", 2, true);
#else
    (void)stack;
#endif
}

void ApplyAndroidShadowDistance(PPCRegister& shadowExtent)
{
#ifdef __ANDROID__
    if (!Config::UseShortShadowDistance() || !shadowExtent.u32)
        return;

    // WorldIntersectionCSM passes a fresh Vector2 built for the light camera.
    // Scale its orthographic footprint, keeping the game's cascade count and light depth range.
    auto* extent = static_cast<be<float>*>(g_memory.Translate(shadowExtent.u32));
    const float width = extent[0];
    const float height = extent[1];
    if (std::isfinite(width) && width > 0.0f && std::isfinite(height) && height > 0.0f)
    {
        constexpr float shortExtentScale = 0.65f;
        extent[0] = width * shortExtentScale;
        extent[1] = height * shortExtentScale;
    }
#else
    (void)shadowExtent;
#endif
}

// CreateTexture
PPC_FUNC_IMPL(__imp__sub_82619D00);
PPC_FUNC(sub_82619D00)
{
    auto pName = (stdx::string*)g_memory.Translate(ctx.r4.u32);

    if (*pName == "radermap")
    {
        ctx.r5.u32 = g_radarMapScale;
        ctx.r6.u32 = g_radarMapScale;
    }

    if (*pName == "reflection0")
    {
        const float scale = ReflectionScaleFactor(Config::GetEffectiveReflectionResolution());
        ctx.r5.u32 = static_cast<int>(static_cast<float>(ctx.r5.u32) * scale);
        ctx.r6.u32 = static_cast<int>(static_cast<float>(ctx.r6.u32) * scale);
    }

    // RenderMefiress
    if (*pName == "user0")
    {
        const auto resolution = static_cast<uint32_t>(Config::GetEffectiveShadowResolution());
        ctx.r5.u32 = resolution;
        ctx.r6.u32 = resolution;
    }

#if _DEBUG
    auto width = ctx.r5.u32;
    auto height = ctx.r6.u32;
#endif

    g_surfaceCreationName = pName->c_str();
    __imp__sub_82619D00(ctx, base);
    g_surfaceCreationName = nullptr;

#if _DEBUG
    LOGFN_UTILITY("Created texture: {} ({}x{})", pName->c_str(), width, height);
#endif
}

// CreateDepthStencilSurface
PPC_FUNC_IMPL(__imp__sub_82619B88);
PPC_FUNC(sub_82619B88)
{
    auto pName = (stdx::string*)g_memory.Translate(ctx.r4.u32);

    if (g_pBlockName)
    {
        if (strcmp(g_pBlockName, "radermap0") == 0)
        {
            ctx.r5.u32 = g_radarMapScale;
            ctx.r6.u32 = g_radarMapScale;
        }

        // RenderMefiress
        if (strcmp(g_pBlockName, "user0") == 0 && *pName == "depthstencil_256")
        {
            const auto resolution = static_cast<uint32_t>(Config::GetEffectiveShadowResolution());
            ctx.r5.u32 = resolution;
            ctx.r6.u32 = resolution;
        }
    }

    if (*pName == "depthstencil_1_4")
    {
        const float scale = ReflectionScaleFactor(Config::GetEffectiveReflectionResolution());
        ctx.r5.u32 = static_cast<int>(static_cast<float>(ctx.r5.u32) * scale);
        ctx.r6.u32 = static_cast<int>(static_cast<float>(ctx.r6.u32) * scale);
    }
    
#if _DEBUG
    auto width = ctx.r5.u32;
    auto height = ctx.r6.u32;
#endif

    g_surfaceCreationName = pName->c_str();
    __imp__sub_82619B88(ctx, base);
    g_surfaceCreationName = nullptr;

#if _DEBUG
    if (g_pBlockName)
    {
        LOGFN_UTILITY("Created texture for {}: {} ({}x{})", g_pBlockName, pName->c_str(), width, height);
    }
    else
    {
        LOGFN_UTILITY("Created texture: {} ({}x{})", pName->c_str(), width, height);
    }
#endif
}

float ShadowScaleFactor(EShadowResolution ref) {
    switch (ref) {
        case EShadowResolution::x512:
            return 0.5f;
        case EShadowResolution::x1024:
            return 1.0f;
        case EShadowResolution::x2048:
            return 2.0f;
        case EShadowResolution::x4096:
            return 4.0f;
        case EShadowResolution::x8192:
            return 8.0f;
        default:
            return 1.0f;
    }
}

uint32_t Video::ComputeShadowMapSize(uint32_t baseSize)
{
    if (const uint32_t size = Config::GetShadowMapResolutionOverride())
    {
        // CSMTextureSize also feeds the Lua viewport/scissor. Use the requested
        // size directly to avoid applying the legacy multiplier a second time.
        return size;
    }

    const float scale = ShadowScaleFactor(Config::GetEffectiveShadowResolution());
    return static_cast<uint32_t>(static_cast<int>(static_cast<float>(baseSize) * scale));
}

// CreateArrayTexture
PPC_FUNC_IMPL(__imp__sub_82619FF0);
PPC_FUNC(sub_82619FF0)
{
    auto pName = (stdx::string*)g_memory.Translate(ctx.r4.u32);

    if (*pName == "csm")
    {
        if (!Video::s_needsShadowMapResize && Video::RestoreCachedRenderTarget("csm", RenderTargetType::PostEffect))
        {
            ctx.r3.u32 = 1;
            return;
        }

        const uint32_t size = Video::ComputeShadowMapSize(ctx.r5.u32);
        ctx.r5.u32 = size;
        ctx.r6.u32 = size;
    }

    g_surfaceCreationName = pName->c_str();
    __imp__sub_82619FF0(ctx, base);
    g_surfaceCreationName = nullptr;
}

std::string g_renderWorldFBO;

void GetRenderWorldFBO(PPCRegister& name)
{
    auto pName = xpointer(reinterpret_cast<char*>(name.u32));
    g_renderWorldFBO = std::string(pName.get());
}

void FurtherObjectShadows(PPCRegister& scope)
{
    if (g_renderWorldFBO != "shadowmap" || Config::IsLowGraphicsEnabled() || Config::LimitObjectShadowCascades())
        return;

    scope.u32 = 1;
}

bool DisableRadialBlur()
{
    return Config::GetEffectiveRadialBlur() == ERadialBlur::Off;
}

bool DisableKingdomValleyMist()
{
    return Config::DisableKingdomValleyMist;
}

static thread_local bool g_isLoadingEnvMap = false;

void SceneEnvMapLoadTexture()
{
    if (Config::FixEnvironmentMaps)
        g_isLoadingEnvMap = true;
}

void ResourceMgrKeyOverride(PPCRegister& r1, PPCRegister& r28)
{
    if (!g_isLoadingEnvMap)
        return;

    g_isLoadingEnvMap = false;

    // std::string::assign(const std::string&, uint, uint)
    GuestToHostFunction<void>(0x82161D10, r1.u32 + 0x60, r28.u32, 0, 0xFFFFFFFF);
}
