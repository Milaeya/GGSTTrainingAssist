#include "pch.h"

#include "BattleReaderGGST.h"
#include "ModConfig.h"
#include "ModRuntime.h"
#include "TrainingOverlay.h"
#include "asw/AswReader.h"
#include "asw/FrameHook.h"
#include "asw/TrainingIntegration.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace GgstTraining
{
    namespace
    {
        std::atomic<bool> g_running{false};
        HANDLE g_workerThread = nullptr;
        std::wstring g_configPath;
        std::wstring g_logPath;

        std::mutex g_messageMutex;
        std::deque<std::string> g_messages;
        constexpr size_t kMaxQueuedMessages = 1024;

        Config g_config;
        int g_selfSide = -1;
        ULONGLONG g_lastSelfSideCheck = 0;
        std::string g_lastConfigError;
        std::atomic<int> g_diagnosticsIntervalSeconds{10};

        bool LoadConfigFile(
            const std::wstring& path, Config& config, std::string& error);
        bool ReloadConfig();

        void QueueMessage(std::string message)
        {
            std::lock_guard<std::mutex> lock(g_messageMutex);
            if (g_messages.size() >= kMaxQueuedMessages)
                g_messages.pop_front();
            g_messages.push_back(std::move(message));
        }

        void TrimLogIfTooBig()
        {
            constexpr long long kMaxBytes = 1024LL * 1024;
            constexpr long long kKeepBytes = 768LL * 1024;
            constexpr ULONGLONG kCheckPeriodMs = 5000;

            static ULONGLONG lastCheck = 0;
            const ULONGLONG now = GetTickCount64();
            if (now - lastCheck < kCheckPeriodMs)
                return;
            lastCheck = now;

            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            if (!GetFileAttributesExW(g_logPath.c_str(), GetFileExInfoStandard, &attributes))
                return;

            const long long size =
                (static_cast<long long>(attributes.nFileSizeHigh) << 32)
                | static_cast<long long>(attributes.nFileSizeLow);
            if (size <= kMaxBytes)
                return;

            std::string trailing;
            FILE* input = nullptr;
            if (_wfopen_s(&input, g_logPath.c_str(), L"rb") == 0 && input)
            {
                if (_fseeki64(input, size - kKeepBytes, SEEK_SET) == 0)
                {
                    trailing.resize(static_cast<size_t>(kKeepBytes));
                    const size_t read = fread(trailing.data(), 1, trailing.size(), input);
                    trailing.resize(read);
                }
                fclose(input);
            }

            if (trailing.empty())
                return;

            size_t firstLine = 0;
            while (firstLine < trailing.size() && trailing[firstLine] != '\n')
                ++firstLine;
            if (firstLine < trailing.size())
                ++firstLine;

            FILE* output = nullptr;
            if (_wfopen_s(&output, g_logPath.c_str(), L"wb") == 0 && output)
            {
                fwrite(trailing.data() + firstLine, 1, trailing.size() - firstLine, output);
                fclose(output);
            }
        }

        void WriteLog(const char* format, ...)
        {
            if (g_logPath.empty() || !format)
                return;

            TrimLogIfTooBig();

            FILE* file = nullptr;
            if (_wfopen_s(&file, g_logPath.c_str(), L"ab") != 0 || !file)
                return;

            SYSTEMTIME now{};
            GetLocalTime(&now);
            fprintf(file, "[%02u:%02u:%02u] ",
                    now.wHour, now.wMinute, now.wSecond);

            va_list arguments;
            va_start(arguments, format);
            vfprintf(file, format, arguments);
            va_end(arguments);
            fputc('\n', file);
            fclose(file);
        }

        void DrainMessages()
        {
            std::deque<std::string> messages;
            {
                std::lock_guard<std::mutex> lock(g_messageMutex);
                messages.swap(g_messages);
            }

            for (const std::string& message : messages)
                WriteLog("%s", message.c_str());
        }

        void QueueTrainingLog(const char* message)
        {
            if (message)
                QueueMessage(message);
        }

        void QueueTrainingEvent(const char* json, void*)
        {
            if (json && g_config.logResults)
                QueueMessage(std::string("training_result ") + json);
        }

        void ShowTrainingResult(
            const TrainingIntegration::DisplayRequest& request, void*)
        {
            TrainingOverlay::Show(
                static_cast<TrainingOverlay::Kind>(request.kind),
                static_cast<TrainingOverlay::Verdict>(request.verdict),
                request.delta,
                request.side,
                request.measuredFrame);
        }

        SDK::UREDGameCommon* GetGameCommon(SDK::UWorld* world)
        {
            if (!world)
                return nullptr;
            SDK::UGameInstance* gameInstance = world->OwningGameInstance;
            if (!gameInstance)
                return nullptr;
            if (gameInstance->IsA(SDK::UREDGameCommon::StaticClass()))
                return static_cast<SDK::UREDGameCommon*>(gameInstance);
            return SDK::UREDGameCommon::GetInstance();
        }

        SDK::AREDGameState_Battle* GetBattleGameState(SDK::UWorld* world)
        {
            if (!world)
                return nullptr;
            SDK::AGameStateBase* base = world->GameState;
            if (!base || !base->IsA(SDK::AREDGameState_Battle::StaticClass()))
                return nullptr;
            return static_cast<SDK::AREDGameState_Battle*>(base);
        }

        // 训练场判据 = PlayerInfo 运行模式闸门 + 训练场专属对象。
        // 网战/排位的 BattlePlayerInfo[0/1]->0x60 两侧都是 0；本地离线至少一侧
        // 是 0x00010001（训练里「人」是这个值，CPU 是 0）。训练对象会跨模式
        // 残留，所以网战必须在这里被挡掉。
        bool IsTrainingBattle(SDK::AREDGameState_Battle* gameState,
                              SDK::UREDGameCommon* gameCommon,
                              GGST::ERunMode* outRunMode = nullptr)
        {
            if (!gameState)
                return false;

            GGST::FPlayerInfoSnapshot infos[2] = {};
            if (gameCommon)
            {
                infos[0] = GGST::ReadPlayerInfo(gameCommon->BattlePlayerInfo[0]);
                infos[1] = GGST::ReadPlayerInfo(gameCommon->BattlePlayerInfo[1]);
            }
            const GGST::ERunMode runMode = GGST::ClassifyRunMode(infos);
            if (outRunMode) *outRunMode = runMode;
            if (!GGST::TrainingGateAllows(infos)) return false;

            return gameState->TrainingCharacterSettings != nullptr
                || gameState->TrainingAutoCounterManager != nullptr
                || gameState->TrainingComboRecipeManager != nullptr
                || gameState->TrainingActionData != nullptr;
        }

        int ResolveSelfSide(SDK::UWorld* world, ULONGLONG now)
        {
            if (g_config.localSide >= 0)
                return g_config.localSide;

            if (now - g_lastSelfSideCheck < 500)
                return g_selfSide;
            g_lastSelfSideCheck = now;

            const GGST::FBattleState state = GGST::ReadBattleState(world);
            GGST::FSelfConfig selfConfig;
            selfConfig.bMatchSelf = g_config.charaId >= 0;
            selfConfig.CharaID = static_cast<SDK::ECharaID>(g_config.charaId);
            selfConfig.ColorID = g_config.colorId;
            selfConfig.bMatchColor = g_config.colorId >= 0;
            g_selfSide = GGST::FindSelfSide(state, selfConfig);
            return g_selfSide;
        }

        void SampleTrainingFrame()
        {
            SDK::UWorld* world = SDK::UWorld::GetWorld();
            if (!world)
                return;

            SDK::UREDGameCommon* gameCommon = GetGameCommon(world);
            SDK::AREDGameState_Battle* gameState = GetBattleGameState(world);
            if (!gameState)
                return;

            void* engine = GgstAsw::ReadPtr(gameState, GgstAsw::Off::GS_Engine);
            if (!engine)
                return;

            GgstAsw::EngineRef engineRef;
            if (!GgstAsw::ResolveEngine(gameState, engineRef))
                return;

            GGST::ERunMode runMode = GGST::ERunMode::Unknown;
            TrainingIntegration::FrameInput input;
            input.inTraining = IsTrainingBattle(gameState, gameCommon, &runMode);
            input.engine = engine;
            input.playersValid =
                GgstAsw::ReadBoth(engineRef, input.players[0], input.players[1]);
            input.selfSide = ResolveSelfSide(world, GetTickCount64());
            GgstAsw::Read(engine, GgstAsw::Off::ENG_GameFrame, input.gameFrame);

            static GGST::ERunMode lastRunMode = GGST::ERunMode::Unknown;
            if (runMode != lastRunMode)
            {
                lastRunMode = runMode;
                const GGST::FPlayerInfoSnapshot p0 = GGST::ReadPlayerInfo(
                    gameCommon ? gameCommon->BattlePlayerInfo[0] : nullptr);
                const GGST::FPlayerInfoSnapshot p1 = GGST::ReadPlayerInfo(
                    gameCommon ? gameCommon->BattlePlayerInfo[1] : nullptr);
                char message[256];
                std::snprintf(message, sizeof(message),
                    "PlayerInfo mode=%s: 0x38=0x%X/0x%X 0x60=0x%X/0x%X -> training=%d",
                    GGST::RunModeName(runMode),
                    p0.sceneStatus, p1.sceneStatus,
                    p0.localSlot, p1.localSlot,
                    input.inTraining ? 1 : 0);
                QueueMessage(message);
            }

            TrainingIntegration::OnFrame(input);
        }

        void OnGameFrame(void*, void* hud)
        {
            __try
            {
                const ULONGLONG now = GetTickCount64();
                static ULONGLONG lastConfigCheck = 0;
                if (now - lastConfigCheck >= 1000)
                {
                    lastConfigCheck = now;
                    ReloadConfig();
                }
                TrainingOverlay::OnFrame(hud);
                SampleTrainingFrame();
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }

        void OnAfterRender(void*, void* hud)
        {
            __try
            {
                TrainingOverlay::Render(hud);
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                TrainingOverlay::NotifyException();
            }
        }

        TrainingIntegration::Config ToTrainingConfig(const Config& config)
        {
            TrainingIntegration::Config result;
            result.enabled = config.enabled;
            result.mode = static_cast<TrainingIntegration::Mode>(config.mode);
            result.localSide = config.localSide;
            result.fajiGoodFirst = config.fajiGoodFirst;
            result.fajiGoodLast = config.fajiGoodLast;
            result.dtTargetStrike = config.delayTechTargetStrike;
            result.dtTargetCrush = config.delayTechTargetCrush;
            result.dtTolerance = config.delayTechTolerance;
            result.requireTrainingMode = config.requireTrainingMode ? 1 : 0;
            return result;
        }

        void ApplyConfig(const Config& config)
        {
            TrainingIntegration::SetConfig(ToTrainingConfig(config));
            TrainingOverlay::SetEnabled(config.overlayEnabled);
            TrainingOverlay::SetStyle(config.overlayHeight, config.overlayScale);
        }

        bool ReloadConfig()
        {
            Config next = g_config;
            std::string error;
            if (!LoadConfigFile(g_configPath, next, error))
            {
                if (error != g_lastConfigError)
                {
                    g_lastConfigError = error;
                    QueueMessage("config error: " + error);
                }
                return false;
            }
            g_lastConfigError.clear();
            if (ConfigsEqual(next, g_config))
                return true;

            g_config = next;
            g_selfSide = -1;
            g_lastSelfSideCheck = 0;
            g_diagnosticsIntervalSeconds.store(
                g_config.diagnosticsIntervalSeconds,
                std::memory_order_relaxed);
            ApplyConfig(g_config);
            QueueMessage(
                "config reloaded: enabled=" + std::to_string(g_config.enabled)
                + " mode=" + std::to_string(g_config.mode)
                + " side=" + std::to_string(g_config.localSide)
                + " faji=" + std::to_string(g_config.fajiGoodFirst)
                + "~" + std::to_string(g_config.fajiGoodLast)
                + " delayStrike=" + std::to_string(g_config.delayTechTargetStrike)
                + " delayCrush=" + std::to_string(g_config.delayTechTargetCrush));
            return true;
        }

        bool LoadConfigFile(
            const std::wstring& path, Config& config, std::string& error)
        {
            std::error_code errorCode;
            const uintmax_t size = std::filesystem::file_size(path, errorCode);
            if (errorCode)
            {
                error = "cannot stat config file";
                return false;
            }
            if (size == 0 || size > 64 * 1024)
            {
                error = "config file size is invalid";
                return false;
            }

            std::string contents;
            contents.resize(static_cast<size_t>(size));

            FILE* file = nullptr;
            if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || !file)
            {
                error = "cannot open config file";
                return false;
            }
            const size_t bytesRead =
                fread(contents.data(), 1, contents.size(), file);
            fclose(file);
            contents.resize(bytesRead);
            if (contents.size() >= 3
                && static_cast<unsigned char>(contents[0]) == 0xEF
                && static_cast<unsigned char>(contents[1]) == 0xBB
                && static_cast<unsigned char>(contents[2]) == 0xBF)
            {
                contents.erase(0, 3);
            }

            return ParseConfigJson(contents, config, error);
        }

        bool EnsureConfigFile(const std::wstring& path)
        {
            std::error_code errorCode;
            std::filesystem::create_directories(
                std::filesystem::path(path).parent_path(), errorCode);
            if (errorCode)
                return false;

            if (std::filesystem::exists(path, errorCode))
                return !errorCode;

            const std::string defaults = DefaultConfigJson();
            FILE* file = nullptr;
            if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || !file)
                return false;
            const size_t written = fwrite(defaults.data(), 1, defaults.size(), file);
            fclose(file);
            return written == defaults.size();
        }

        std::wstring ConfigDirectory()
        {
            wchar_t localAppData[MAX_PATH * 2]{};
            const DWORD length = GetEnvironmentVariableW(
                L"LOCALAPPDATA", localAppData, _countof(localAppData));
            if (length > 0 && length < _countof(localAppData))
                return std::wstring(localAppData, length) + L"\\GGSTTrainingAssist";

            HMODULE module = nullptr;
            if (!GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                        | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(&StartMod),
                    &module))
            {
                return L".";
            }

            wchar_t modulePath[MAX_PATH * 2]{};
            const DWORD moduleLength =
                GetModuleFileNameW(module, modulePath, _countof(modulePath));
            if (moduleLength == 0 || moduleLength >= _countof(modulePath))
                return L".";

            std::filesystem::path directory =
                std::filesystem::path(modulePath).parent_path();
            return directory.wstring();
        }

        DWORD WINAPI WorkerMain(void*)
        {
            const TrainingIntegration::Config trainingConfig =
                ToTrainingConfig(g_config);
            TrainingIntegration::Start(trainingConfig, &QueueTrainingEvent, nullptr);
            TrainingIntegration::SetLogFn(&QueueTrainingLog);
            TrainingIntegration::SetDisplayFn(&ShowTrainingResult, nullptr);

            TrainingOverlay::SetLog(&QueueTrainingLog);
            TrainingOverlay::SetEnabled(g_config.overlayEnabled);
            TrainingOverlay::SetStyle(g_config.overlayHeight, g_config.overlayScale);

            FrameHook::Callbacks callbacks;
            callbacks.onFrame = &OnGameFrame;
            callbacks.onAfterRender = &OnAfterRender;
            const FrameHook::Status hook =
                FrameHook::Install(FrameHook::Config{}, callbacks);

            WriteLog("standalone mod started: config=%ls",
                     g_configPath.c_str());
            WriteLog("training enabled=%d mode=%d side=%d; frameHook=%s (%s)",
                     g_config.enabled ? 1 : 0,
                     g_config.mode,
                     g_config.localSide,
                     hook.installed ? "installed" : "fallback-poll",
                     hook.reason);

            ULONGLONG lastPoll = 0;
            ULONGLONG lastDiagnostic = 0;

            while (g_running.load(std::memory_order_relaxed))
            {
                __try
                {
                    const ULONGLONG now = GetTickCount64();

                    if (!FrameHook::IsInstalled() && now - lastPoll >= 16)
                    {
                        lastPoll = now;
                        static ULONGLONG lastFallbackConfigCheck = 0;
                        if (now - lastFallbackConfigCheck >= 1000)
                        {
                            lastFallbackConfigCheck = now;
                            ReloadConfig();
                        }
                        SampleTrainingFrame();
                    }

                    DrainMessages();

                    const ULONGLONG interval =
                        static_cast<ULONGLONG>(
                            g_diagnosticsIntervalSeconds.load(
                                std::memory_order_relaxed)) * 1000;
                    if (interval > 0 && now - lastDiagnostic >= interval)
                    {
                        lastDiagnostic = now;
                        WriteLog("%s | %s | hookCalls=%llu",
                                 TrainingIntegration::StatusLine(),
                                 TrainingOverlay::StatusLine(),
                                 static_cast<unsigned long long>(
                                     FrameHook::CallCount()));
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                }

                Sleep(4);
            }

            DrainMessages();
            FrameHook::Uninstall();
            TrainingIntegration::Stop();
            TrainingOverlay::Reset();
            WriteLog("standalone mod stopped");
            return 0;
        }
    }

    bool StartMod()
    {
        bool expected = false;
        if (!g_running.compare_exchange_strong(expected, true))
            return true;

        const std::wstring directory = ConfigDirectory();
        g_configPath = directory + L"\\config.json";
        g_logPath = directory + L"\\GGSTTrainingAssist.log";

        if (!EnsureConfigFile(g_configPath))
        {
            g_running.store(false);
            return false;
        }

        std::string error;
        if (!LoadConfigFile(g_configPath, g_config, error))
        {
            g_config = Config{};
            WriteLog("config load failed, using defaults: %s", error.c_str());
        }
        ValidateConfig(g_config);
        g_diagnosticsIntervalSeconds.store(
            g_config.diagnosticsIntervalSeconds,
            std::memory_order_relaxed);

        g_workerThread = CreateThread(nullptr, 0, WorkerMain, nullptr, 0, nullptr);
        if (!g_workerThread)
        {
            g_running.store(false);
            WriteLog("failed to create worker thread: %lu", GetLastError());
            return false;
        }
        return true;
    }

    void StopMod()
    {
        if (!g_running.exchange(false))
            return;

        if (g_workerThread)
        {
            WaitForSingleObject(g_workerThread, 3000);
            CloseHandle(g_workerThread);
            g_workerThread = nullptr;
        }
    }
}
