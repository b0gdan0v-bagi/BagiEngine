#include "McpConnectSetup.h"

#include <Widgets/McpConnect/EditorAgents.h>
#include <Widgets/McpConnect/McpTerminalEnvironment.h>

namespace BECore {

    namespace {

        constexpr StringView kCommentPrefix = "# ";
        constexpr int64_t kSecondsPerMinute = 60;
        constexpr int64_t kSecondsPerHour = 3600;
        constexpr int64_t kSecondsPerDay = 86400;

        String MakeExportLines(StringView url, StringView token) {
            return Format("export {}={}\nexport {}={}\n", kMcpUrlVariable, url, kMcpTokenVariable, token);
        }

        // The block as comment lines: pasted whole into a shell it does nothing, and the person strips the marks when saving it as a file
        void AppendCommented(String& text, StringView block) {
            while (!block.empty()) {
                const size_t end = block.find('\n');
                const StringView line = block.substr(0, end);
                text.append(kCommentPrefix.data(), line.empty() ? 1 : kCommentPrefix.size());
                text.append(line.data(), line.size());
                text.push_back('\n');
                block = end == StringView::npos ? StringView() : block.substr(end + 1);
            }
        }

        void AppendSetup(String& text, const EditorAgentSetup& setup, StringView url) {
            for (const EditorAgentSetupPart& part : setup.parts) {
                const String expanded = ExpandEditorAgentText(part.text, url);
                if (part.kind == EditorAgentSetupPartKind::Comment) {
                    text.push_back('\n');
                    AppendCommented(text, expanded);
                    continue;
                }
                text.append(expanded);
                if (&part != &setup.parts.back()) {
                    text.push_back('\n');
                }
            }
        }

    }  // namespace

    String MakeMcpConnectSetup(const EditorAgent* agent, uint16_t port, StringView token) {
        const String url = MakeMcpServerUrl(port);
        if (agent == nullptr) {
            String text = Format("# URL: {}\n# Header: Authorization: Bearer {}\n", url, token);
            text.append(MakeExportLines(url, token));
            return text;
        }
        String text = MakeExportLines(url, token);
        if (agent->setup) {
            AppendSetup(text, *agent->setup, url);
        }
        return text;
    }

    String FormatMcpCallAge(Optional<int64_t> seconds) {
        if (!seconds) {
            return String("never");
        }
        const int64_t age = *seconds < 0 ? 0 : *seconds;
        if (age < kSecondsPerMinute) {
            return Format("{} s ago", age);
        }
        if (age < kSecondsPerHour) {
            return Format("{} min ago", age / kSecondsPerMinute);
        }
        if (age < kSecondsPerDay) {
            return Format("{} h ago", age / kSecondsPerHour);
        }
        return Format("{} d ago", age / kSecondsPerDay);
    }

}  // namespace BECore
