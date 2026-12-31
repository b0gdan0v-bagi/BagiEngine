#include "ExportUpload.h"

#include <BECore/File/File.h>
#include <BECore/Utils/ChildProcess.h>

namespace BECore {

    namespace {

        /// The report is the one line of standard output, and no line of standard error starts so
        constexpr char kReportStart = '{';

        class UploadProcess final : public IExportProcess {
        public:
            UploadProcess(UniquePtr<ChildProcess> child, File log) : _child(std::move(child)), _log(std::move(log)) {}

            Optional<int> Poll() override {
                if (_exitCode) {
                    return _exitCode;
                }
                const Optional<int> code = _child->Poll(_lines);
                bool written = false;
                for (String& line : _lines) {
                    if (!line.empty() && line.front() == kReportStart) {
                        _report = std::move(line);
                        continue;
                    }
                    line.push_back('\n');
                    // The log is for reading along: a line it loses changes nothing of the send
                    static_cast<void>(_log.Write(line));
                    written = true;
                }
                if (written) {
                    static_cast<void>(_log.Flush());
                }
                if (code) {
                    static_cast<void>(_log.Close());
                    _child.reset();
                    _exitCode = code;
                }
                return _exitCode;
            }

            void Cancel() override {
                if (_child) {
                    _child->Terminate();
                }
            }

            StringView GetReport() const override {
                return _report;
            }

        private:
            UniquePtr<ChildProcess> _child;
            File _log;
            Vector<String> _lines;
            String _report;
            Optional<int> _exitCode;
        };

    }  // namespace

    Vector<String> BuildExportUploadLaunch(StringView tool, StringView name, StringView engineVersion, Span<const String> folders) {
        return BuildBagiCiPut(tool, {.kind = BagiCiKinds::app, .paths = {folders.begin(), folders.end()}, .name = String(name), .engineVersion = String(engineVersion)});
    }

    std::expected<ExportUploadReport, String> ParseExportUploadReport(StringView line) {
        Optional<BagiCiPutReport> report = ParseBagiCiPutReport(line);
        if (!report) {
            return std::unexpected(String("the upload tool answered nothing the editor can read"));
        }
        return std::move(*report);
    }

    Optional<float> ParseExportUploadProgress(StringView line) {
        const Optional<BagiCiProgressLine> read = ParseBagiCiProgressLine(line);
        return read ? Optional<float>(read->fraction) : std::nullopt;
    }

    std::expected<UniquePtr<IExportProcess>, String> StartExportUpload(Span<const String> arguments, StringView log, uint32_t killGraceMs) {
        // The log is opened first, so no program runs that nothing can report
        auto file = File::Open(log, FileMode::Write);
        if (!file) {
            return std::unexpected(std::move(file.error()));
        }
        ChildProcessOptions options;
        options.arguments.assign(arguments.begin(), arguments.end());
        options.errorLines = true;
        options.killGraceMs = killGraceMs;
        auto child = ChildProcess::Start(std::move(options));
        if (!child) {
            return std::unexpected(std::move(child.error()));
        }
        return UniquePtr<IExportProcess>(MakeUnique<UploadProcess>(std::move(*child), std::move(*file)));
    }

}  // namespace BECore
