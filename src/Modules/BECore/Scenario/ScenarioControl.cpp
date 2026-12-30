#include "ScenarioControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scenario/ScenarioAnswers.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr StringView kExtension = ".jsonl";
        constexpr size_t kMaxNameBytes = 64;

        bool IsScenarioName(StringView name) {
            if (name.empty() || name.size() > kMaxNameBytes) {
                return false;
            }
            return eastl::all_of(name.begin(), name.end(), AsciiText::IsNameCharacter) && !PathIsDeviceName(name);
        }

        ControlError BadName(StringView name) {
            return MakeControlError(ControlErrors::kInvalidParams, "'name' has to be 1 to {} characters of A-Z, a-z, 0-9, '_' and '-', and no Windows device name such as nul or com1, not '{}'"_format(
                                                                       kMaxNameBytes, CutScenarioText(name)));
        }

        /// False after it failed the call
        [[nodiscard]] bool CheckName(ControlCall& call, StringView name) {
            if (IsScenarioName(name)) {
                return true;
            }
            call.Fail(BadName(name));
            return false;
        }

        String FileNameOf(StringView name) {
            return "{}{}"_format(name, kExtension);
        }

        ControlError UnknownScenario(StringView name) {
            return MakeControlError(ScenarioControlErrors::kUnknownScenario, "there is no scenario '{}' (scenario_list names them)"_format(CutScenarioText(name)));
        }

    }  // namespace

    ScenarioControl::ScenarioControl(ControlService& service, IScenarioHost& host, const FileSystem& files)
        : _service(service), _files(files), _runner(service, host), _recorder(service, host,
                                                                              [this](StringView name, StringView text) -> std::expected<void, ControlError> {
                                                                                  std::expected<ScenarioWriteAnswer, ControlError> written = Write(name, text);
                                                                                  if (!written) {
                                                                                      return std::unexpected(std::move(written.error()));
                                                                                  }
                                                                                  return {};
                                                                              }),
          _job(_runner), _jobHandle(service.Jobs().RegisterKind(kScenarioJobKind, _job)) {
        service.RegisterHandler("scenario_list", [this](ControlCall& call) { HandleList(call); });
        service.RegisterHandler("scenario_write", [this](ControlCall& call) { HandleWrite(call); });
        service.RegisterHandler("scenario_run", [this](ControlCall& call) { HandleRun(call); });

        service.DescribeMethod("scenario_list",
                               {"The playtest scenarios of the project; with `name`, the text of that one", {{"name", "string", false, "A scenario, without '.jsonl'"}}, /*quiet=*/true});
        service.DescribeMethod("scenario_write", {"Writes a whole scenario file of the project, after checking it",
                                                  {{"name", "string", true, "Letters, digits, '_' and '-'; the file is scenarios/<name>.jsonl"},
                                                   {"text", "string", true, "The JSON lines: a header and one line per call"}}});
        service.DescribeMethod("scenario_run", {"Plays scenarios in the editor, one or all, and answers a job; job_status {id, wait} gives the report as `result`",
                                                {{"name", "string", false, "One scenario; without it every scenario of the project"},
                                                 {"update", "boolean", false, "Write the missing and changed reference pictures from this run; no expectation changes"}}});
    }

    ScenarioControl::~ScenarioControl() {
        _service.UnregisterHandler("scenario_list");
        _service.UnregisterHandler("scenario_write");
        _service.UnregisterHandler("scenario_run");
    }

    String ScenarioControl::GetWriteFolder() const {
        const Path& root = _files.GetContentOverlay().Empty() ? _files.GetRootPath() : _files.GetContentOverlay();
        return String((root / kScenarioFolder).View());
    }

    Vector<String> ScenarioControl::GetReadFolders() const {
        Vector<String> folders{GetWriteFolder()};
        if (!_files.GetContentOverlay().Empty()) {
            folders.push_back(String((_files.GetRootPath() / kScenarioFolder).View()));
        }
        return folders;
    }

    String ScenarioControl::FindFile(StringView name) const {
        for (const String& folder : GetReadFolders()) {
            const Path path = Path(folder) / FileNameOf(name);
            if (GetFileInfo(path)) {
                return String(path.View());
            }
        }
        return {};
    }

    Vector<String> ScenarioControl::ListNames() const {
        Vector<String> names;
        for (const String& folder : GetReadFolders()) {
            if (!IsDirectory(folder)) {
                continue;
            }
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&names](StringView file, FileKind kind) {
                if (kind == FileKind::File && file.ends_with(kExtension)) {
                    const StringView name = file.substr(0, file.size() - kExtension.size());
                    if (IsScenarioName(name)) {
                        names.emplace_back(name.begin(), name.end());
                    }
                }
                return true;
            });
            if (!walked) {
                LOG_WARNING("[Scenario] {}", walked.error());
            }
        }
        eastl::sort(names.begin(), names.end());
        names.erase(eastl::unique(names.begin(), names.end()), names.end());
        return names;
    }

    ScenarioRunEntry ScenarioControl::Load(StringView name, StringView path) const {
        ScenarioRunEntry entry;
        entry.name.assign(name.begin(), name.end());
        const StringView folder = PathParent(path);
        entry.folder.assign(folder.begin(), folder.end());
        entry.writeFolder = GetWriteFolder();
        const std::expected<String, String> text = ReadTextFile(path, ScenarioLimits::kMaxFileBytes);
        if (!text) {
            entry.refusal = text.error();
            return entry;
        }
        std::expected<Scenario, ScenarioFileError> scenario = ParseScenario(*text);
        if (!scenario) {
            entry.refusal = DescribeScenarioError(FileNameOf(name), scenario.error());
            return entry;
        }
        entry.scenario = std::move(*scenario);
        return entry;
    }

    Vector<ScenarioListing> ScenarioControl::List() const {
        Vector<ScenarioListing> listings;
        for (const String& name : ListNames()) {
            ScenarioRunEntry entry = Load(name, FindFile(name));
            ScenarioListing& listing = listings.emplace_back();
            listing.name = name;
            listing.title = std::move(entry.scenario.header.title);
            if (!entry.refusal.empty()) {
                listing.error = std::move(entry.refusal);
            }
        }
        return listings;
    }

    std::expected<void, ControlError> ScenarioControl::StartRecording(StringView name) {
        if (!IsScenarioName(name)) {
            return std::unexpected(BadName(name));
        }
        if (_runner.IsRunning()) {
            return std::unexpected(MakeControlError(ScenarioErrors::kBusy, "a run of scenarios is under way"));
        }
        return _recorder.Start(name);
    }

    std::expected<ScenarioWriteAnswer, ControlError> ScenarioControl::Write(StringView name, StringView text) {
        const std::expected<Scenario, ScenarioFileError> scenario = ParseScenario(text);
        if (!scenario) {
            return std::unexpected(MakeControlError(ScenarioControlErrors::kBadScenario, DescribeScenarioError(FileNameOf(name), scenario.error())));
        }
        const Path path = Path(GetWriteFolder()) / FileNameOf(name);
        if (const std::expected<void, String> written = WriteFileAtomically(path, text); !written) {
            return std::unexpected(MakeControlError(ControlErrors::kInternalError, written.error()));
        }
        _service.ReportFileTouch("{}/{}"_format(kScenarioFolder, FileNameOf(name)), ControlFileChange::PastUndo);
        ++_writeSerial;
        ScenarioWriteAnswer answer;
        answer.name.assign(name.begin(), name.end());
        answer.path = String(path.View());
        answer.steps = scenario->steps.size();
        return answer;
    }

    std::expected<void, ControlError> ScenarioControl::Run(Optional<StringView> name, bool updateReferences, IntrusivePtr<ControlClient> asker) {
        if (_recorder.IsRecording()) {
            return std::unexpected(MakeControlError(ScenarioErrors::kBusy, "a recording is under way"));
        }
        Vector<ScenarioRunEntry> entries;
        if (name) {
            const String path = IsScenarioName(*name) ? FindFile(*name) : String();
            if (path.empty()) {
                return std::unexpected(UnknownScenario(*name));
            }
            entries.push_back(Load(*name, path));
        } else {
            for (const String& each : ListNames()) {
                entries.push_back(Load(each, FindFile(each)));
            }
            if (entries.empty()) {
                return std::unexpected(MakeControlError(ScenarioControlErrors::kUnknownScenario, "the project has no scenario"));
            }
        }
        std::expected<void, ControlError> started = _runner.Start(std::move(entries), updateReferences, std::move(asker));
        if (started) {
            _recorder.ForgetOutcome();
            _job.NoteStarted();
        }
        return started;
    }

    void ScenarioControl::HandleList(ControlCall& call) const {
        if (!FindGivenParam(call.Params(), "name")) {
            ScenarioListAnswer answer;
            for (ScenarioListing& listing : List()) {
                ScenarioListItemAnswer& item = answer.scenarios.emplace_back();
                item.name = std::move(listing.name);
                item.title = std::move(listing.title);
                item.error = std::move(listing.error);
            }
            call.ReplyObject(answer);
            return;
        }
        const std::expected<String, ControlError> name = RequireParamString(call.Params(), "name");
        if (!name) {
            call.Fail(name.error());
            return;
        }
        if (!CheckName(call, *name)) {
            return;
        }
        const String path = FindFile(*name);
        if (path.empty()) {
            call.Fail(UnknownScenario(*name));
            return;
        }
        std::expected<String, String> text = ReadTextFile(path, ScenarioLimits::kMaxFileBytes);
        if (!text) {
            call.Fail(ControlErrors::kInternalError, text.error());
            return;
        }
        ScenarioTextAnswer answer;
        answer.name = *name;
        const std::expected<Scenario, ScenarioFileError> scenario = ParseScenario(*text);
        if (scenario) {
            answer.title = scenario->header.title;
        } else {
            answer.error = DescribeScenarioError(FileNameOf(*name), scenario.error());
        }
        answer.text = std::move(*text);
        call.ReplyObject(answer);
    }

    void ScenarioControl::HandleWrite(ControlCall& call) {
        const std::expected<String, ControlError> name = RequireParamString(call.Params(), "name");
        if (!name) {
            call.Fail(name.error());
            return;
        }
        const std::expected<String, ControlError> text = RequireParamString(call.Params(), "text");
        if (!text) {
            call.Fail(text.error());
            return;
        }
        if (!CheckName(call, *name)) {
            return;
        }
        const std::expected<ScenarioWriteAnswer, ControlError> answer = Write(*name, *text);
        if (!answer) {
            call.Fail(answer.error());
            return;
        }
        call.ReplyObject(*answer);
    }

    void ScenarioControl::HandleRun(ControlCall& call) {
        const std::expected<Optional<String>, ControlError> name = ReadOptionalParam<String>(call.Params(), "name");
        if (!name) {
            call.Fail(name.error());
            return;
        }
        const std::expected<Optional<bool>, ControlError> update = ReadOptionalParam<bool>(call.Params(), "update");
        if (!update) {
            call.Fail(update.error());
            return;
        }
        const Optional<uint64_t> before = _service.Jobs().GetOperation(kScenarioJobKind);
        Optional<StringView> wanted;
        if (*name) {
            wanted = StringView(**name);
        }
        if (const std::expected<void, ControlError> started = Run(wanted, update->value_or(false), IntrusivePtr<ControlClient>(call.GetClient())); !started) {
            call.Fail(started.error());
            return;
        }
        ScenarioRunAnswer answer;
        answer.scenarios = _runner.GetProgress().scenarioCount;
        if (before) {
            answer.job = _service.Jobs().Adopt(kScenarioJobKind, IntrusivePtr<ControlClient>(call.GetClient()), *before);
        }
        call.ReplyObject(answer);
    }

}  // namespace BECore
