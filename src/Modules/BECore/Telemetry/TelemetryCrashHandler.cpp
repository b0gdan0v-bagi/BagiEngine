#include "TelemetryCrashHandler.h"

#include <BECore/Assert/AssertEvent.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/TelemetryCrashPlatform.h>
#include <BECore/Telemetry/TelemetryCrashReport.h>
#include <BECore/Telemetry/TelemetryCrashText.h>
#include <BECore/Utils/EngineVersion.h>
#include <SDL3/SDL_platform.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxHeaderBytes = 1024;
        constexpr size_t kMaxReasonBytes = 512;

        using LogLine = TelemetryCrashText<kTelemetryCrashLogLineBytes>;

        // Process state, written on the main thread and read by the handler: a signal handler gets no context of its own
        TelemetryCrashText<kMaxHeaderBytes> g_header;
        Array<LogLine, kTelemetryCrashLogLines> g_lines;
        std::atomic<size_t> g_lineCount{0};  // every line since the install; the ring holds the last ones
        bool g_installed = false;

        void AppendHeaderLine(StringView key, StringView value) {
            g_header.Append(key);
            g_header.Append(TelemetryCrashFormat::kSeparator);
            g_header.AppendOneLine(value);
            g_header.Append("\n");
        }

        /// The source file of a `__FILE__` literal from its `src` folder on: what stands before is the folder of the build machine
        StringView SourcePathOf(StringView file) {
            const size_t slash = file.rfind("/src/");
            const size_t backslash = file.rfind("\\src\\");
            const size_t at = slash != StringView::npos ? slash : backslash;
            if (at != StringView::npos) {
                return file.substr(at + 1);
            }
            const size_t name = file.find_last_of("/\\");
            return name != StringView::npos ? file.substr(name + 1) : file;
        }

        /// The number of the report of a site that has none yet; nullopt for a known site and when the run has its share
        Optional<size_t> TakeSite(TelemetryAssertSites& sites, const char* file, int line) {
            for (size_t i = 0; i < sites.count; ++i) {
                // By text: the literal of a header differs from one translation unit to another
                if (sites.sites[i].line == line && StringView(sites.sites[i].file) == StringView(file)) {
                    return std::nullopt;
                }
            }
            if (sites.count == sites.sites.size()) {
                return std::nullopt;
            }
            sites.sites[sites.count] = {file, line};
            return ++sites.count;  // the crash has slot 0
        }

    }  // namespace

    namespace Detail {

        void WriteCrashReport(size_t slot, StringView kind, StringView reason) {
            CrashFile file(slot);
            if (!file.IsOpen()) {
                return;
            }
            const auto writeLine = [&file](StringView key, StringView value) {
                file.Write(key);
                file.Write(TelemetryCrashFormat::kSeparator);
                file.Write(value);
                file.Write("\n");
            };
            writeLine(TelemetryCrashFormat::kKind, kind);
            writeLine(TelemetryCrashFormat::kReason, reason);
            file.Write(g_header.View());
            file.Write(TelemetryCrashFormat::kStack);
            file.Write("\n");
            file.WriteStack();
            file.Write(TelemetryCrashFormat::kLog);
            file.Write("\n");
            const size_t count = g_lineCount.load(std::memory_order_acquire);
            for (size_t i = count > g_lines.size() ? count - g_lines.size() : 0; i < count; ++i) {
                file.Write(g_lines[i % g_lines.size()].View());
                file.Write("\n");
            }
        }

    }  // namespace Detail

    UniquePtr<TelemetryCrashHandler> TelemetryCrashHandler::Install(const Setup& setup, TelemetryAssertSites& sites) {
        if (g_installed) {
            return nullptr;
        }
        for (size_t slot = 0; slot < setup.reports.size(); ++slot) {
            if (!Detail::PrepareCrashPath(slot, setup.reports[slot].View())) {
                return nullptr;
            }
        }
        g_header.Clear();
        AppendHeaderLine(TelemetryCrashFormat::kEngine, kEngineVersion);
        AppendHeaderLine(TelemetryCrashFormat::kApp, setup.app);
        AppendHeaderLine(TelemetryCrashFormat::kAppVersion, setup.appVersion);
        g_header.Append(TelemetryCrashFormat::kContentVersion);
        g_header.Append(TelemetryCrashFormat::kSeparator);
        g_header.AppendNumber(kContentVersion);
        g_header.Append("\n");
        AppendHeaderLine(TelemetryCrashFormat::kPlatform, SDL_GetPlatform());
        AppendHeaderLine(TelemetryCrashFormat::kImage, Detail::DescribeCrashImage());
        g_lineCount.store(0, std::memory_order_release);
        if (!Detail::InstallCrashHooks()) {
            return nullptr;
        }
        g_installed = true;
        return MakeUnique<TelemetryCrashHandler>(PassKey<TelemetryCrashHandler>{}, sites);
    }

    TelemetryCrashHandler::TelemetryCrashHandler(PassKey<TelemetryCrashHandler>, TelemetryAssertSites& sites) : _sites(sites) {
        Subscribe<LogEvent, &TelemetryCrashHandler::OnLog>(this);
        // Connected after the engine's handlers, so it runs before them: the report is written before DebugBreakHandler traps
        Subscribe<AssertEvent, &TelemetryCrashHandler::OnAssert>(this);
    }

    TelemetryCrashHandler::~TelemetryCrashHandler() {
        AssertEvent::UnsubscribeAll(this);  // under its lock: a worker may be emitting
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

    void TelemetryCrashHandler::OnAssert(const AssertEvent& event) {
        if (event.type == AssertType::Expect) {
            return;
        }
        const Optional<size_t> slot = TakeSite(_sites, event.file, event.line);
        if (!slot) {
            return;
        }
        TelemetryCrashText<kMaxReasonBytes> reason;
        reason.AppendOneLine(SourcePathOf(event.file));
        reason.Append(":");
        reason.AppendNumber(static_cast<uint64_t>(event.line));
        for (const char* part : {event.expression, event.message}) {
            if (part != nullptr) {
                reason.Append(TelemetryCrashFormat::kSeparator);
                reason.AppendOneLine(part);
            }
        }
        Detail::WriteCrashReport(*slot, event.type == AssertType::FatalError ? "fatal" : "assert", reason.View());
    }

}  // namespace BECore
