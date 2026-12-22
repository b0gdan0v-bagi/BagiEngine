#include "TelemetryCrashHandler.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/TelemetryCrashPlatform.h>
#include <BECore/Telemetry/TelemetryCrashText.h>
#include <BECore/Utils/EngineVersion.h>
#include <SDL3/SDL_platform.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxHeaderBytes = 1024;

        using LogLine = TelemetryCrashText<kTelemetryCrashLogLineBytes>;

        // Process state, written on the main thread and read by the handler: a signal handler gets no context of its own
        TelemetryCrashText<kMaxHeaderBytes> g_header;
        Array<LogLine, kTelemetryCrashLogLines> g_lines;
        std::atomic<size_t> g_lineCount{0};  // every line since the install; the ring holds the last ones
        bool g_installed = false;

        void AppendHeaderLine(StringView key, StringView value) {
            g_header.Append(key);
            g_header.Append(": ");
            g_header.AppendOneLine(value);
            g_header.Append("\n");
        }

    }  // namespace

    namespace Detail {

        void WriteCrashReport(StringView kind, StringView reason) {
            CrashFile file;
            if (!file.IsOpen()) {
                return;
            }
            file.Write("kind: ");
            file.Write(kind);
            file.Write("\nreason: ");
            file.Write(reason);
            file.Write("\n");
            file.Write(g_header.View());
            file.Write("stack:\n");
            file.WriteStack();
            file.Write("log:\n");
            const size_t count = g_lineCount.load(std::memory_order_acquire);
            for (size_t i = count > g_lines.size() ? count - g_lines.size() : 0; i < count; ++i) {
                file.Write(g_lines[i % g_lines.size()].View());
                file.Write("\n");
            }
        }

    }  // namespace Detail

    UniquePtr<TelemetryCrashHandler> TelemetryCrashHandler::Install(const Setup& setup) {
        if (g_installed || !Detail::PrepareCrashPath(setup.crashReport.View())) {
            return nullptr;
        }
        g_header.Clear();
        AppendHeaderLine("engine", kEngineVersion);
        AppendHeaderLine("app", setup.app);
        AppendHeaderLine("appVersion", setup.appVersion);
        g_header.Append("contentVersion: ");
        g_header.AppendNumber(kContentVersion);
        g_header.Append("\n");
        AppendHeaderLine("platform", SDL_GetPlatform());
        AppendHeaderLine("image", Detail::DescribeCrashImage());
        g_lineCount.store(0, std::memory_order_release);
        if (!Detail::InstallCrashHooks()) {
            return nullptr;
        }
        g_installed = true;
        return MakeUnique<TelemetryCrashHandler>(PassKey<TelemetryCrashHandler>{});
    }

    TelemetryCrashHandler::TelemetryCrashHandler(PassKey<TelemetryCrashHandler>) {
        Subscribe<LogEvent, &TelemetryCrashHandler::OnLog>(this);
    }

    TelemetryCrashHandler::~TelemetryCrashHandler() {
        Detail::RemoveCrashHooks();
        g_installed = false;
    }

    void TelemetryCrashHandler::OnLog(const LogEvent& event) {
        const size_t count = g_lineCount.load(std::memory_order_relaxed);
        LogLine& line = g_lines[count % g_lines.size()];
        line.Clear();
        line.Append("[");
        line.Append(EnumUtils<LogLevel>::ToString(event.level));
        line.Append("] ");
        line.AppendOneLine(event.message);
        // A report written by another thread meanwhile may hold this line torn
        g_lineCount.store(count + 1, std::memory_order_release);
    }

}  // namespace BECore
