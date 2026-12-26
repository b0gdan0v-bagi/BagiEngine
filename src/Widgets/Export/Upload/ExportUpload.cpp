#include "ExportUpload.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Utils/ChildProcess.h>

namespace BECore {

    namespace {

        /// The report is the one line of standard output, and no line of standard error starts so
        constexpr char kReportStart = '{';
        constexpr float kPercent = 100.0f;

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

        Optional<ExportUploadStatus> StatusOfWord(StringView word) {
            if (word == "sent") {
                return ExportUploadStatus::Sent;
            }
            if (word == "already") {
                return ExportUploadStatus::Already;
            }
            if (word == "failed") {
                return ExportUploadStatus::Failed;
            }
            return std::nullopt;
        }

        /// A member that is a text, null or absent; false for another kind
        bool ReadOptionalText(JsonView object, StringView key, String& text) {
            const Optional<JsonView> member = FindParam(object, key);
            if (!member || member->IsNull()) {
                return true;
            }
            const Optional<String> read = GetParamString(object, key);
            if (!read) {
                return false;
            }
            text = *read;
            return true;
        }

    }  // namespace

    namespace {

        Optional<String>& UploadToolOfTest() {
            static Optional<String> tool;
            return tool;
        }

    }  // namespace

    const Optional<String>& GetExportUploadTool() {
        if (const Optional<String>& replaced = UploadToolOfTest()) {
            static const Optional<String> none;
            return replaced->empty() ? none : replaced;
        }
        static const Optional<String> tool = FindProgram(kExportUploadProgram);
        return tool;
    }

    void SetExportUploadTool(Optional<String> tool) {
        UploadToolOfTest() = eastl::move(tool);
    }

    Vector<String> BuildExportUploadLaunch(StringView tool, StringView name, StringView engineVersion, Span<const String> folders) {
        Vector<String> arguments;
        arguments.emplace_back(tool.data(), tool.size());
        arguments.emplace_back("put");
        if (!name.empty()) {
            arguments.emplace_back("--name");
            arguments.emplace_back(name.data(), name.size());
        }
        if (!engineVersion.empty()) {
            arguments.emplace_back("--engine-version");
            arguments.emplace_back(engineVersion.data(), engineVersion.size());
        }
        for (const String& folder : folders) {
            arguments.emplace_back(folder);
        }
        return arguments;
    }

    std::expected<ExportUploadReport, String> ParseExportUploadReport(StringView line) {
        const auto refuse = [] { return std::unexpected(String("the upload tool answered nothing the editor can read")); };
        JsonTape tape;
        if (!tape.Parse(line)) {
            return refuse();
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            return refuse();
        }
        ExportUploadReport report;
        const Optional<bool> ok = GetParamBool(root, "ok");
        const Optional<JsonView> builds = FindParam(root, "builds");
        if (!ok || !builds || !builds->IsArray() || !ReadOptionalText(root, "error", report.error) || !ReadOptionalText(root, "page", report.page)) {
            return refuse();
        }
        report.ok = *ok;
        for (const JsonView item : builds->Items()) {
            ExportUploadBuild& build = report.builds.emplace_back();
            const Optional<String> word = item.IsObject() ? GetParamString(item, "status") : std::nullopt;
            const Optional<ExportUploadStatus> status = word ? StatusOfWord(*word) : std::nullopt;
            if (!status || !ReadOptionalText(item, "error", build.error)) {
                return refuse();
            }
            build.status = *status;
        }
        return report;
    }

    Optional<float> ParseExportUploadProgress(StringView line) {
        if (!line.starts_with('[') || !line.ends_with('%')) {
            return std::nullopt;
        }
        const size_t slash = line.find('/');
        const size_t close = line.find(']');
        // The file name between them may hold spaces, so the percent is what follows the last one
        const size_t space = line.rfind(' ');
        if (slash == StringView::npos || close == StringView::npos || space == StringView::npos || slash > close || space < close) {
            return std::nullopt;
        }
        const Optional<uint32_t> index = StringUtils::ParseNumber<uint32_t>(line.substr(1, slash - 1));
        const Optional<uint32_t> count = StringUtils::ParseNumber<uint32_t>(line.substr(slash + 1, close - slash - 1));
        const Optional<uint32_t> percent = StringUtils::ParseNumber<uint32_t>(line.substr(space + 1, line.size() - space - 2));
        if (!index || !count || !percent || *index == 0 || *index > *count || static_cast<float>(*percent) > kPercent) {
            return std::nullopt;
        }
        return (static_cast<float>(*index - 1) + static_cast<float>(*percent) / kPercent) / static_cast<float>(*count);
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
