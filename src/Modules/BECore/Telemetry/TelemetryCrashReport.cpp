#include "TelemetryCrashReport.h"

namespace BECore {

    namespace {

        constexpr StringView kHomeMark = "~";
        constexpr StringView kTokenKey = "token=";
        constexpr StringView kTokenMark = "***";
        /// What ends the value of a token: in a URL, a query or a quoted text
        constexpr StringView kTokenEnds = " \t&\"'";

        void ReplaceAll(String& text, StringView what, StringView with) {
            for (size_t at = StringView(text).find(what); at != StringView::npos; at = StringView(text).find(what, at + with.size())) {
                text.replace(at, what.size(), with.data(), with.size());
            }
        }

        /// The text as it may leave the device
        String Scrubbed(StringView text, StringView homeFolder) {
            String out(text.data(), text.size());
            while (homeFolder.ends_with('/') || homeFolder.ends_with('\\')) {
                homeFolder.remove_suffix(1);
            }
            // A home of one character is the root, which every path begins with
            if (homeFolder.size() > 1) {
                ReplaceAll(out, homeFolder, kHomeMark);
                // Windows names the folder with backslashes, a Path of the engine with slashes
                String slashed(homeFolder.data(), homeFolder.size());
                ReplaceAll(slashed, "\\", "/");
                ReplaceAll(out, slashed, kHomeMark);
            }
            for (size_t at = StringView(out).find(kTokenKey); at != StringView::npos; at = StringView(out).find(kTokenKey, at)) {
                at += kTokenKey.size();
                const size_t end = std::min(StringView(out).find_first_of(kTokenEnds, at), out.size());
                out.replace(at, end - at, kTokenMark.data(), kTokenMark.size());
                at += kTokenMark.size();
            }
            return out;
        }

        void ReadHeaderLine(TelemetryCrash& crash, StringView line, StringView homeFolder) {
            const size_t at = line.find(TelemetryCrashFormat::kSeparator);
            if (at == StringView::npos) {
                return;
            }
            const StringView key = line.substr(0, at);
            const StringView value = line.substr(at + TelemetryCrashFormat::kSeparator.size());
            if (key == TelemetryCrashFormat::kKind) {
                crash.kind = Scrubbed(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kReason) {
                crash.reason = Scrubbed(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kEngine) {
                crash.engine = Scrubbed(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kAppVersion) {
                crash.appVersion = Scrubbed(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kContentVersion) {
                crash.contentVersion = StringUtils::ParseNumber<uint32_t>(value).value_or(0);
            } else if (key == TelemetryCrashFormat::kPlatform) {
                crash.platform = Scrubbed(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kImage) {
                crash.image = Scrubbed(value, homeFolder);
            } else if (key == TelemetryCrashFormat::kStream) {
                crash.stream = Scrubbed(value, homeFolder);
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
                lines->push_back(Scrubbed(line, homeFolder));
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
