#include "CurlRequest.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_timer.h>

namespace BECore {

    namespace {

        constexpr uint32_t kConnectSeconds = 30;
        constexpr uint32_t kPollMs = 20;
        /// Short: quitting the editor waits for a request still under way
        constexpr uint32_t kKillGraceMs = 500;
        constexpr size_t kMaxHeaderLineBytes = 64 * 1024;
        constexpr size_t kMaxHeaderBytes = 256 * 1024;
        constexpr char kDelete = 0x7F;
        /// Starts the head of a response, so a dump of several is told apart
        constexpr StringView kStatusLineStart = "HTTP/";

        /// @p value between the quotes of a config line
        std::expected<void, String> AppendQuoted(String& config, StringView value) {
            config.push_back('"');
            for (const char symbol : value) {
                if ((symbol >= 0 && symbol < ' ') || symbol == kDelete) {
                    return std::unexpected(String("a request holds a control character"));
                }
                if (symbol == '"' || symbol == '\\') {
                    config.push_back('\\');
                }
                config.push_back(symbol);
            }
            config.append("\"\n");
            return {};
        }

        std::expected<CurlAnswer, String> RunConfigured(const CurlRequest& request, const std::atomic<bool>& cancel) {
            ChildProcessOptions options;
            options.arguments = MakeCurlArguments(request);
            options.maxLineBytes = kMaxHeaderLineBytes;
            options.killGraceMs = kKillGraceMs;
            auto process = ChildProcess::Start(std::move(options));
            if (!process) {
                return std::unexpected(std::move(process.error()));
            }

            CurlAnswer answer;
            Vector<String> lines;
            String status;
            for (;;) {
                if (cancel.load()) {
                    return std::unexpected(String("cancelled"));
                }
                const Optional<int> exitCode = (*process)->Poll(lines);
                for (const String& line : lines) {
                    // The status `--write-out` prints is the last line that is not empty
                    if (!line.empty() && line != "\r") {
                        status = line;
                    }
                    if (answer.headers.size() + line.size() < kMaxHeaderBytes) {
                        answer.headers.append(line);
                        answer.headers.push_back('\n');
                    }
                }
                if (exitCode) {
                    answer.exitCode = *exitCode;
                    break;
                }
                SDL_Delay(kPollMs);
            }
            answer.httpStatus = StringUtils::ParseNumber<int>(AsciiText::TrimWhitespace(status)).value_or(0);
            String error = (*process)->GetErrorTail();
            std::replace(error.begin(), error.end(), '\n', ' ');
            answer.error = String(AsciiText::TrimWhitespace(error));
            return answer;
        }

    }  // namespace

    Vector<String> MakeCurlArguments(const CurlRequest& request) {
        // `-q` must come first: a person's `.curlrc` could follow redirects or write the headers elsewhere
        Vector<String> arguments = {String(request.program), "-q", "--silent", "--show-error", "--globoff", "--proto", "=https", "--connect-timeout", Format("{}", kConnectSeconds),
                                    // Through the pipe: a file of headers would hold the session, readable as the umask says
                                    "--dump-header", "-", "--write-out", "\\n%{http_code}\\n", "--config", String(request.configFile.View())};
        arguments.insert(arguments.end(), request.options.begin(), request.options.end());
        return arguments;
    }

    std::expected<String, String> MakeCurlConfig(StringView url, StringView cookie) {
        String config = "url = ";
        if (const auto quoted = AppendQuoted(config, url); !quoted) {
            return std::unexpected(quoted.error());
        }
        if (!cookie.empty()) {
            config.append("header = ");
            const String header = Format("Cookie: {}", cookie);
            if (const auto quoted = AppendQuoted(config, header); !quoted) {
                return std::unexpected(quoted.error());
            }
        }
        return config;
    }

    Vector<String> FindResponseHeaders(StringView headers, StringView name) {
        Vector<String> values;
        TextReader reader(headers);
        while (const Optional<StringView> line = reader.ReadLine()) {
            if (line->starts_with(kStatusLineStart)) {
                // A proxy's answer or an interim one precedes the response itself
                values.clear();
                continue;
            }
            const size_t colon = line->find(':');
            if (colon != StringView::npos && AsciiText::EqualsIgnoreCase(line->substr(0, colon), name)) {
                const StringView value = AsciiText::TrimWhitespace(line->substr(colon + 1));
                values.emplace_back(value.data(), value.size());
            }
        }
        return values;
    }

    std::expected<CurlAnswer, String> RunCurlRequest(const CurlRequest& request, const std::atomic<bool>& cancel) {
        const auto config = MakeCurlConfig(request.url, request.cookie);
        if (!config) {
            return std::unexpected(config.error());
        }
        if (const auto written = WritePrivateFile(request.configFile.View(), *config); !written) {
            return std::unexpected(written.error());
        }
        auto answer = RunConfigured(request, cancel);
        if (const auto removed = RemoveFile(request.configFile.View()); !removed) {
            LOG_WARNING("Editor: the config of a request stays: {}", removed.error());
        }
        return answer;
    }

}  // namespace BECore
