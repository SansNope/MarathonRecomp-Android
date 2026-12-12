#include "app.h"
#include <gpu/video.h>
#include <hid/message/messages.h>
#include <hid/hid.h>
#include <install/installer.h>
#include <kernel/function.h>
#include <os/process.h>
#include <os/logger.h>
#include <patches/audio_patches.h>
#include <patches/patches.h>
#include <ui/game_window.h>
#include <user/config.h>
#include <user/paths.h>
#include <user/registry.h>
#include <utils/message_box.h>
#include <xxHashMap.h>
#ifdef __ANDROID__
#include <os/android/frame_diagnostics.h>
#include <os/android/main_thread_android.h>
#endif

static std::thread::id g_mainThreadId = std::this_thread::get_id();
extern std::array<XXH64_hash_t, 29> g_taskUpdatesOnPause;

void App::Restart(std::vector<std::string> restartArgs)
{
    LOGN("Restarting game.");
    os::process::StartProcess(os::process::GetExecutablePath(), restartArgs, os::process::GetWorkingDirectory());
    Exit();
}

void App::Exit()
{
    LOGN("Exiting game.");
    Config::Save();

#ifdef _WIN32
    timeEndPeriod(1);
#endif

#ifdef __ANDROID__
    LOGN("[startup] Normal game exit");
#endif
    std::_Exit(0);
}

void App::CheckIntegrity(IntegrityCheckType type)
{
    if (type != IntegrityCheckType::UserRequest)
    {
        std::string msg;

        if (type == IntegrityCheckType::GameDataError)
            msg = Localise("IntegrityCheck_GameError");
        else if (type == IntegrityCheckType::DlcDataError)
            msg = Localise("IntegrityCheck_DlcError");

        LOGFN_ERROR("Game/DLC read error ({}); validating installed files in '{}'.",
            type == IntegrityCheckType::GameDataError ? "DiscReadError" : "StorageReadError",
            GetGamePath().string());

        SimpleMessageBox::Show(MessageType::Error, msg);
    }

    Journal journal;
    double lastProgressMiB = 0.0;
    double lastTotalMib = 0.0;

    Installer::checkInstallIntegrity(GetGamePath(), journal, [&]()
    {
        constexpr double MiBDivisor = 1024.0 * 1024.0;
        constexpr double MiBProgressThreshold = 128.0;
        double progressMiB = double(journal.progressCounter) / MiBDivisor;
        double totalMiB = double(journal.progressTotal) / MiBDivisor;
        if (journal.progressCounter > 0)
        {
            if ((progressMiB - lastProgressMiB) > MiBProgressThreshold)
            {
                LOGFN("Checking files: {:.2f} MiB / {:.2f} MiB", progressMiB, totalMiB);
                lastProgressMiB = progressMiB;
            }
        }
        else
        {
            if ((totalMiB - lastTotalMib) > MiBProgressThreshold)
            {
                LOGFN("Scanning files: {:.2f} MiB", totalMiB);
                lastTotalMib = totalMiB;
            }
        }

        return true;
    });

    if (journal.lastResult == Journal::Result::Success)
    {
        SimpleMessageBox::Show(MessageType::Info, Localise("IntegrityCheck_Success"));
        Exit();
    }
    else
    {
#ifdef __ANDROID__
        const auto msg = fmt::format(
            "Integrity check failed ({}).\n\nPlease use 'Verify game files' or reinstall the game / DLC in the launcher.",
            journal.lastErrorMessage);
        SimpleMessageBox::Show(MessageType::Error, msg);
        Exit();
#else
        char msg[512];
        snprintf(msg, sizeof(msg), Localise("IntegrityCheck_Failed").c_str(), journal.lastErrorMessage.c_str());
        const std::vector options = { Localise("Common_Yes"), Localise("Common_No") };

        int buttonId = 0;
        ChoiceMessageBox::Show(MessageType::Error, msg, options, &buttonId);

        if (buttonId == 0)
            Restart({ type == IntegrityCheckType::DlcDataError ? "--install-dlc" : "--install" });
        else
            Exit();
#endif
    }
}

// Sonicteam::AppMarathon::AppMarathon
PPC_FUNC_IMPL(__imp__sub_8262A568);
PPC_FUNC(sub_8262A568)
{
    App::s_isInit = true;
    App::s_language = Config::Language;

    Sonicteam::Globals::Init();
    Registry::Save();

    struct RenderConfig
    {
        be<uint32_t> Width;
        be<uint32_t> Height;
    };

    auto pRenderConfig = reinterpret_cast<RenderConfig*>(g_memory.Translate(ctx.r4.u32));
    pRenderConfig->Width = Video::s_viewportWidth;
    pRenderConfig->Height = Video::s_viewportHeight;

    auto pAudioEngine = Sonicteam::AudioEngineXenon::GetInstance();
    pAudioEngine->m_MusicVolume = Config::MusicVolume;
    pAudioEngine->m_EffectsVolume = Config::EffectsVolume;

    LOGFN_UTILITY("Changed resolution: {}x{}", pRenderConfig->Width.get(), pRenderConfig->Height.get());

    __imp__sub_8262A568(ctx, base);

    App::s_pApp = (Sonicteam::AppMarathon*)g_memory.Translate(ctx.r3.u32);

    InitPatches();
}

#ifdef __ANDROID__
// Capture the archive vector around its two startup insertions.
PPC_FUNC_IMPL(__imp__sub_822D9150);
PPC_FUNC(sub_822D9150)
{
    const uint32_t caller = ctx.lr;
    if (caller != 0x825EB2C0 && caller != 0x825EB330)
    {
        __imp__sub_822D9150(ctx, base);
        return;
    }

    const auto* vector = reinterpret_cast<const be<uint32_t>*>(base + ctx.r3.u32);

    const auto logVector = [&](const char* phase)
    {
        LOGF("Startup archive vector {} (caller={:#010x}): begin={:#010x} end={:#010x} limit={:#010x}.",
            phase, caller, vector[1].get(), vector[2].get(), vector[3].get());
    };

    logVector("before");
    __imp__sub_822D9150(ctx, base);
    logVector("after");
}
#endif

// Sonicteam::DocMarathonState::Update
PPC_FUNC_IMPL(__imp__sub_825EA610);
PPC_FUNC(sub_825EA610)
{
    auto pDoc = reinterpret_cast<Sonicteam::DocMarathonState*>(base + ctx.r3.u32);

    Video::WaitOnSwapChain();
#ifdef __ANDROID__
    os::android::perf::BeginDocUpdate();
#endif

    // Correct small delta time errors.
    if (Config::FPS >= FPS_MIN && Config::FPS < FPS_MAX)
    {
        double targetDeltaTime = 1.0 / Config::FPS;

        if (abs(ctx.f1.f64 - targetDeltaTime) < 0.00001)
            ctx.f1.f64 = targetDeltaTime;
    }

    App::s_deltaTime = ctx.f1.f64;
    App::s_time += App::s_deltaTime;

    // This function can also be called by the loading thread,
    // which SDL does not like. To prevent the OS from thinking
    // the process is unresponsive, we will flush while waiting
    // for the pipelines to finish compiling in video.cpp.
#ifdef __ANDROID__
    // On Android this also blocks the game while the activity is paused (SDL's block-on-pause).
    if (os::android::IsMainThread())
#else
    if (std::this_thread::get_id() == g_mainThreadId)
#endif
    {
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        GameWindow::Update();
    }

    // Allow variable FPS when config is not 60 FPS.
    pDoc->m_VFrame = Config::FPS != 60;

    AudioPatches::Update(App::s_deltaTime);

    __imp__sub_825EA610(ctx, base);

    App::s_isPaused = pDoc->m_PauseFlags.get();

    if (App::s_isPaused)
    {
        // Update visual tasks for resizing buffers on pause.
        pDoc->m_pRootTask->Walk([](Sonicteam::SoX::Engine::Task* in_pTask) -> bool
        {
            if ((in_pTask->m_Flags & 4) != 0)
                return true;

            const auto taskNameHash = HashStr(in_pTask->GetName());

            if (std::find(g_taskUpdatesOnPause.begin(), g_taskUpdatesOnPause.end(), taskNameHash) != g_taskUpdatesOnPause.end())
                in_pTask->Update();

            return true;
        });
    }

    const bool gameMode = pDoc->GetDocMode("GameMode") != nullptr;
    HID::GetManager()->BroadcastMessage<HID::MsgSetMouseCapture>(gameMode && !App::s_isPaused);
#ifdef __ANDROID__
    if (gameMode && !App::s_isLoading && os::android::IsMainThread())
    {
        static bool reported = false;
        if (!reported)
        {
            LOGN("[startup] GameMode update outside loading");
            reported = true;
        }
    }
    os::android::perf::EndDocUpdate();
#endif
}

PPC_FUNC_IMPL(__imp__sub_82582648);
PPC_FUNC(sub_82582648)
{
    struct File
    {
    public:
        MARATHON_INSERT_PADDING(4);
        xpointer<const char> pFilePath;
        MARATHON_INSERT_PADDING(0x0C);
        be<uint32_t> Length;
        be<uint32_t> Capacity;
    };

    auto pFile = reinterpret_cast<File*>(base + ctx.r5.u32);

    if (pFile->pFilePath && pFile->Length > 0)
        LOGFN_UTILITY("Loading file: {}", pFile->pFilePath.get());

    __imp__sub_82582648(ctx, base);
}

PPC_FUNC_IMPL(__imp__sub_82744840);
PPC_FUNC(sub_82744840)
{
    LOG_UTILITY("RenderFrame");

    __imp__sub_82744840(ctx, base);
}

#if _DEBUG
// Sonicteam::SpanverseHeap::Alloc
PPC_FUNC_IMPL(__imp__sub_825E7918);
PPC_FUNC(sub_825E7918)
{
    os::logger::Log(fmt::format("Allocated {} bytes", ctx.r3.u32), os::logger::ELogType::Utility, "Sonicteam::SpanverseHeap");
    __imp__sub_825E7918(ctx, base);
}

// Sonicteam::SpanverseHeap::Free
PPC_FUNC_IMPL(__imp__sub_825E7958);
PPC_FUNC(sub_825E7958)
{
    os::logger::Log(fmt::format("Freed {:08X}", ctx.r3.u32), os::logger::ELogType::Utility, "Sonicteam::SpanverseHeap");
    __imp__sub_825E7958(ctx, base);
}
#endif

#if _DEBUG
PPC_FUNC_IMPL(__imp__sub_825822D0);
PPC_FUNC(sub_825822D0)
{
    LOG_UTILITY("!!!");

    __imp__sub_825822D0(ctx, base);
}
#endif

// DiscReadError
PPC_FUNC(sub_82537750)
{
    App::CheckIntegrity(IntegrityCheckType::GameDataError);
}

// StorageReadError
PPC_FUNC(sub_825B1588)
{
    App::CheckIntegrity(IntegrityCheckType::DlcDataError);
}

std::array<XXH64_hash_t, 29> g_taskUpdatesOnPause =
{
    HashStr("root"),
    HashStr("TL_Debug"),
    HashStr("TL_PrepareMain"),
    HashStr("TL_Main"),
    HashStr("TL_HeadUpDisplay"),
    HashStr("TL_PrepareRender"),
    HashStr("TL_NonStopTask"),
    HashStr("ResumeWorkerThreadTask"),
    HashStr("ThreadResumeTask"),
    HashStr("Cameraman"),
    HashStr("PrepareShadowTask"),
    HashStr("GameRootTask"),
    HashStr("Task"),
    HashStr("TaskAdapter"),
    HashStr("HUDMainDisplay"),
    HashStr("PostprocessControllerTask"),
    HashStr("PrepareRenderTask"),
    HashStr("PrepareFrameSynchronizerTask"),
    HashStr("FrameSynchronizerTask"),
    HashStr("BoundingBoxSynchronizerTask"),
    HashStr("FrustumCullingTask"),
    HashStr("UpdateResourceInFrustumTask"),
    HashStr("GameModeNonStop"),
    HashStr("ObjectAqaMercurySmall"),
    HashStr("ObjectAqaPond"),
    HashStr("ReflectionManager"),
    HashStr("ReflectionArea"),
    HashStr("HintWindowTask"),
    HashStr("HUDMessageWindow")
};
