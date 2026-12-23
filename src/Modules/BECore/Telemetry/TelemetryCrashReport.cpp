#include "TelemetryCrashReport.h"

#include <BECore/Telemetry/TelemetryScrubber.h>

namespace BECore {

    namespace {

        void ReadHeaderLine(TelemetryCrash& crash, StringView line, StringView homeFolder) {
            const size_t at = line.find(TelemetryCrashFormat::kSeparator);
            if (at == StringView::npos) {
                return;
            }
            const StringView key = line.substr(0, at);
            const StringView value = line.substr(at + TelemetryCrashFormat::kSeparator.size());
            if (key == TelemetryCrashFormat::kKind) {
                crash.kind = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kReason) {
                crash.reason = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kEngine) {
                crash.engine = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kAppVersion) {
                crash.appVersion = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kContentVersion) {
                crash.contentVersion = StringUtils::ParseNumber<uint32_t>(value).value_or(0);
            } else if (key == TelemetryCrashFormat::kPlatform) {
                crash.platform = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kImage) {
                crash.image = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kStream) {
                crash.stream = ScrubTelemetryText(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kStarted) {
                crash.started = StringUtils::ParseNumber<int64_t>(value).value_or(0);
            }
        }

    }  // namespace

    Optional<TelemetryCrash> ParseTelemetryCrashReport(StringView text, StringView homeFolder) {
        TelemetryCrash crash;
        Vector<String>* lines = nullptr;  // of the section being read; the header has none
        while (!text.empty()) {
            const size_t end = std::min(text.find('\n'), text.size());
            const StringView line = text.substr(0, end);
            text.remove_prefix(std::min(end + 1, text.size()));
            if (lines != &crash.log && line == TelemetryCrashFormat::kLog) {
                lines = &crash.log;
            } else if (lines == nullptr && line == TelemetryCrashFormat::kStack) {
                lines = &crash.stack;
            } else if (lines != nullptr) {
                lines->push_back(ScrubTelemetryText(line, homeFolder));
            } else {
                ReadHeaderLine(crash, line, homeFolder);
            }
        }
        if (crash.kind.empty()) {
            return std::nullopt;
        }
        return crash;
    }

}  // namespace BECore
