#include "TelemetryLogTail.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/TelemetryCrashText.h>

namespace BECore {

    namespace {

        using Line = TelemetryCrashText<kTelemetryLogLineBytes>;

        // Process state, written on the main thread and read by the crash handler
        Array<Line, kTelemetryLogLines> g_lines;
        std::atomic<size_t> g_lineCount{0};  // every line since the start; the ring holds the last ones
        bool g_started = false;

    }  // namespace

    UniquePtr<TelemetryLogTail> TelemetryLogTail::Start() {
        if (g_started) {
            return nullptr;
        }
        g_started = true;
        return MakeUnique<TelemetryLogTail>(PassKey<TelemetryLogTail>{});
    }

    TelemetryLogTail::TelemetryLogTail(PassKey<TelemetryLogTail>) {
        Subscribe<LogEvent, &TelemetryLogTail::OnLog>(this);
    }

    TelemetryLogTail::~TelemetryLogTail() {
        g_lineCount.store(0, std::memory_order_release);
        g_started = false;
    }

    void TelemetryLogTail::Visit(FunctionRef<void(StringView)> visit) {
        const size_t count = g_lineCount.load(std::memory_order_acquire);
        for (size_t i = count > g_lines.size() ? count - g_lines.size() : 0; i < count; ++i) {
            visit(g_lines[i % g_lines.size()].View());
        }
    }

    Vector<String> TelemetryLogTail::Copy() {
        Vector<String> lines;
        Visit([&lines](StringView line) { lines.emplace_back(line.data(), line.size()); });
        return lines;
    }

    void TelemetryLogTail::OnLog(const LogEvent& event) {
        const size_t count = g_lineCount.load(std::memory_order_relaxed);
        Line& line = g_lines[count % g_lines.size()];
        line.Clear();
        line.Append("[");
        line.Append(EnumUtils<LogLevel>::ToString(event.level));
        line.Append("] ");
        line.AppendOneLine(event.message);
        g_lineCount.store(count + 1, std::memory_order_release);
    }

}  // namespace BECore
