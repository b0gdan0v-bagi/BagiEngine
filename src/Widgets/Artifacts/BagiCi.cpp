#include "BagiCi.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/Environment.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxLineBytes = 300;
        constexpr float kPercent = 100.0f;
        /// In code points: what the server keeps of a note
        constexpr size_t kMaxNoteCodePoints = 300;
        /// The name a progress line gives while the files are packed; a file that is sent has an extension
        constexpr StringView kPackingName = "packing";
        constexpr StringView kUnreadable = "bagi-ci answered nothing the editor can read";
        constexpr StringView kNoReason = "bagi-ci gave no reason";

        struct FoundProgram {
            bool looked = false;
            Optional<String> program;
        };

        FoundProgram& Found() {
            static FoundProgram found;
            return found;
        }

        StringView TrimmedLine(StringView line) {
            const size_t first = line.find_first_not_of(" \t\r");
            if (first == StringView::npos) {
                return {};
            }
            return line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
        }

        /// The lines of @p text that are not blank, the last first, until @p visit answers false
        template <typename TVisit>
        void ForEachLineBackwards(StringView text, TVisit visit) {
            while (!text.empty()) {
                const size_t end = text.rfind('\n');
                const StringView line = TrimmedLine(end == StringView::npos ? text : text.substr(end + 1));
                if (!line.empty() && !visit(line)) {
                    return;
                }
                text = end == StringView::npos ? StringView() : text.substr(0, end);
            }
        }

        bool ReadText(JsonView object, StringView key, String& text) {
            const Optional<String> read = GetParamString(object, key);
            if (!read) {
                return false;
            }
            text = *read;
            return true;
        }

        bool IsAbsent(JsonView object, StringView key) {
            const Optional<JsonView> member = FindParam(object, key);
            return !member || member->IsNull();
        }

        /// A member that is a text, null or absent; false for another type
        bool ReadOptionalText(JsonView object, StringView key, String& text) {
            return IsAbsent(object, key) || ReadText(object, key, text);
        }

        bool ReadBuild(JsonView object, BagiCiBuild& build) {
            const Optional<int64_t> id = GetParamInt(object, "id");
            const Optional<int64_t> size = GetParamInt(object, "size");
            if (!id || *id <= 0 || !size || *size < 0) {
                return false;
            }
            build.id = *id;
            build.size = static_cast<uint64_t>(*size);
            if (!ReadText(object, "project", build.project) || build.project.empty() || !ReadText(object, "sha256", build.sha256) || !ReadText(object, "note", build.note) ||
                !ReadText(object, "machine", build.machine) || !ReadText(object, "madeAt", build.madeAt)) {
                return false;
            }
            if (!ReadOptionalText(object, "engineVersion", build.engineVersion) || !ReadOptionalText(object, "kind", build.kind) || !ReadOptionalText(object, "platform", build.platform) ||
                !ReadOptionalText(object, "file", build.file)) {
                return false;
            }
            if (!IsAbsent(object, "contentVersion")) {
                const Optional<int64_t> version = GetParamInt(object, "contentVersion");
                if (!version || *version < 0 || *version > std::numeric_limits<uint32_t>::max()) {
                    return false;
                }
                build.contentVersion = static_cast<uint32_t>(*version);
            }
            return true;
        }

        /// A reported error for the person
        String ReasonOf(StringView error) {
            return error.empty() ? String(kNoReason) : Utf8::OneLineText(error, kMaxLineBytes);
        }

        String ReportedReason(JsonView object) {
            const Optional<String> error = GetParamString(object, "error");
            return ReasonOf(error ? StringView(*error) : StringView());
        }

        /// Why a command that printed no report ended
        String SilentReason(const BagiCiAnswer& answer) {
            String reason = LastBagiCiLine(answer.errorTail);
            return reason.empty() ? Format("bagi-ci ended with {} and said nothing", answer.exitCode) : reason;
        }

        /// The root of the report of @p answer, which says with `ok` how it went
        std::expected<JsonView, String> ParseReport(const BagiCiAnswer& answer, JsonTape& tape) {
            if (answer.report.empty()) {
                return std::unexpected(SilentReason(answer));
            }
            if (!tape.Parse(answer.report)) {
                return std::unexpected(String(kUnreadable));
            }
            const JsonView root(tape, 0);
            if (!root.IsObject() || !GetParamBool(root, "ok")) {
                return std::unexpected(String(kUnreadable));
            }
            return root;
        }

        /// ParseReport of a command that says `ok` only when it did what it was asked
        std::expected<JsonView, String> ReadReport(const BagiCiAnswer& answer, JsonTape& tape) {
            auto root = ParseReport(answer, tape);
            if (root && !*GetParamBool(*root, "ok")) {
                return std::unexpected(ReportedReason(*root));
            }
            return root;
        }

        Optional<BagiCiPutStatus> StatusOfWord(StringView word) {
            if (word == "sent") {
                return BagiCiPutStatus::Sent;
            }
            if (word == "already") {
                return BagiCiPutStatus::Already;
            }
            if (word == "failed") {
                return BagiCiPutStatus::Failed;
            }
            return std::nullopt;
        }

    }  // namespace

    Optional<String> FindBagiCi(const Optional<String>& variable) {
        if (variable) {
            // No folders: a bare name is no path, so it gives no program
            return FindProgramIn(*variable, {});
        }
        return FindProgram(kBagiCiProgram);
    }

    const Optional<String>& GetBagiCi() {
        FoundProgram& found = Found();
        if (!found.looked) {
            found.program = FindBagiCi(ReadEnvironmentVariable(kBagiCiVariable));
            found.looked = true;
        }
        return found.program;
    }

    void SetBagiCiForTests(Optional<String> program) {
        Found() = {true, std::move(program)};
    }

    bool IsBagiCiKind(StringView kind) {
        const auto isLetter = [](char c) { return c >= 'a' && c <= 'z'; };
        const auto isAllowed = [&isLetter](char c) { return isLetter(c) || (c >= '0' && c <= '9') || c == '-'; };
        return !kind.empty() && isLetter(kind.front()) && eastl::all_of(kind.begin(), kind.end(), isAllowed);
    }

    Vector<String> BuildBagiCiList(StringView program, PoolString kind, StringView project) {
        Vector<String> arguments{String(program), String("builds"), String("--kind"), String(kind.ToStringView())};
        if (!project.empty()) {
            arguments.emplace_back(Format("--project={}", project));
        }
        arguments.emplace_back("--json");
        return arguments;
    }

    Vector<String> BuildBagiCiGet(StringView program, PoolString kind, StringView into, Optional<int64_t> build, StringView project) {
        Vector<String> arguments{String(program), String("get")};
        // A project is the program's default, and a program that takes no `--kind` here still gets one
        if (kind != BagiCiKinds::project) {
            arguments.emplace_back(Format("--kind={}", kind.ToStringView()));
        }
        arguments.emplace_back(Format("--into={}", into));
        if (build) {
            arguments.emplace_back(Format("--build={}", *build));
        }
        // `--` last but one: the name is the server's and may start with a dash
        arguments.emplace_back("--");
        arguments.emplace_back(String(project));
        return arguments;
    }

    Vector<String> BuildBagiCiPut(StringView program, const BagiCiPutRequest& request) {
        Vector<String> arguments{String(program), String("put")};
        // Joined: a name of a project may start with a dash and would be read as an option of its own
        if (!request.name.empty()) {
            arguments.emplace_back(Format("--name={}", request.name));
        }
        if (!request.engineVersion.empty()) {
            arguments.emplace_back(Format("--engine-version={}", request.engineVersion));
        }
        if (request.contentVersion) {
            arguments.emplace_back(Format("--content-version={}", *request.contentVersion));
        }
        for (const String& path : request.paths) {
            // A bare path is an app to the program; every other kind has a flag of its own name
            arguments.emplace_back(request.kind == BagiCiKinds::app ? path : Format("--{}={}", request.kind.ToStringView(), path));
        }
        if (request.note) {
            arguments.emplace_back(Format("--note={}", *request.note));
        }
        return arguments;
    }

    String BuildBagiCiNote(StringView text, Optional<int64_t> from) {
        const String suffix = from ? Format(" (from #{})", *from) : String();
        String note = Utf8::OneLineText(text);
        size_t end = 0;
        for (size_t count = suffix.size(); end < note.size() && count < kMaxNoteCodePoints; ++count) {
            Utf8::DecodeNext(note, end);
        }
        note.resize(end);
        while (!note.empty() && note.back() == ' ') {
            note.pop_back();
        }
        if (note.empty() && !suffix.empty()) {
            return String(StringView(suffix).substr(1));
        }
        note += suffix;
        return note;
    }

    std::expected<BagiCiList, String> ReadBagiCiList(const BagiCiAnswer& answer) {
        JsonTape tape;
        const auto root = ReadReport(answer, tape);
        if (!root) {
            return std::unexpected(root.error());
        }
        const Optional<JsonView> builds = FindParam(*root, "builds");
        if (!builds || !builds->IsArray()) {
            return std::unexpected(String(kUnreadable));
        }
        BagiCiList list;
        for (const JsonView item : builds->Items()) {
            if (!ReadBuild(item, list.builds.emplace_back())) {
                return std::unexpected(String(kUnreadable));
            }
        }
        return list;
    }

    std::expected<BagiCiFetched, String> ReadBagiCiFetched(const BagiCiAnswer& answer) {
        JsonTape tape;
        const auto root = ReadReport(answer, tape);
        if (!root) {
            return std::unexpected(root.error());
        }
        BagiCiFetched fetched;
        const Optional<JsonView> build = FindParam(*root, "build");
        // A program that names no `path` names a folder
        const StringView pathKey = IsAbsent(*root, "path") ? StringView("folder") : StringView("path");
        if (!ReadText(*root, pathKey, fetched.path) || !build || !ReadBuild(*build, fetched.build)) {
            return std::unexpected(String(kUnreadable));
        }
        return fetched;
    }

    Optional<BagiCiPutReport> ParseBagiCiPutReport(StringView line) {
        JsonTape tape;
        if (!tape.Parse(line)) {
            return std::nullopt;
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            return std::nullopt;
        }
        BagiCiPutReport report;
        const Optional<bool> ok = GetParamBool(root, "ok");
        const Optional<JsonView> builds = FindParam(root, "builds");
        if (!ok || !builds || !builds->IsArray() || !ReadOptionalText(root, "error", report.error) || !ReadOptionalText(root, "page", report.page)) {
            return std::nullopt;
        }
        report.ok = *ok;
        for (const JsonView item : builds->Items()) {
            BagiCiPutRow& row = report.builds.emplace_back();
            const Optional<String> word = item.IsObject() ? GetParamString(item, "status") : std::nullopt;
            const Optional<BagiCiPutStatus> status = word ? StatusOfWord(*word) : std::nullopt;
            if (!status || !ReadOptionalText(item, "error", row.error)) {
                return std::nullopt;
            }
            row.status = *status;
            if (BagiCiBuild build; row.status != BagiCiPutStatus::Failed && ReadBuild(item, build)) {
                row.build = std::move(build);
            }
        }
        return report;
    }

    std::expected<BagiCiSent, String> ReadBagiCiPut(const BagiCiAnswer& answer) {
        if (answer.report.empty()) {
            return std::unexpected(SilentReason(answer));
        }
        Optional<BagiCiPutReport> report = ParseBagiCiPutReport(answer.report);
        if (!report || (report->builds.empty() && report->ok)) {
            return std::unexpected(String(kUnreadable));
        }
        if (report->builds.empty()) {
            // Failed or stopped before the first item
            return std::unexpected(ReasonOf(report->error));
        }
        // The row's own status counts: a send that was stopped afterwards is sent all the same
        BagiCiPutRow& row = report->builds.front();
        if (row.status == BagiCiPutStatus::Failed) {
            return std::unexpected(ReasonOf(row.error));
        }
        if (!row.build) {
            return std::unexpected(String(kUnreadable));
        }
        return BagiCiSent{std::move(*row.build), row.status == BagiCiPutStatus::Already};
    }

    Optional<BagiCiProgressLine> ParseBagiCiProgressLine(StringView line) {
        if (!line.starts_with('[') || !line.ends_with('%')) {
            return std::nullopt;
        }
        const size_t slash = line.find('/');
        const size_t close = line.find(']');
        // The file name may hold spaces, so the percent is what follows the last one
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
        const float fraction = (static_cast<float>(*index - 1) + static_cast<float>(*percent) / kPercent) / static_cast<float>(*count);
        return BagiCiProgressLine{fraction, line.substr(close + 1, space - close - 1)};
    }

    Optional<BagiCiProgress> ParseBagiCiProgress(StringView errorTail) {
        Optional<BagiCiProgress> progress;
        ForEachLineBackwards(errorTail, [&progress](StringView line) {
            const Optional<BagiCiProgressLine> read = ParseBagiCiProgressLine(line);
            if (!read) {
                return true;
            }
            progress = BagiCiProgress{read->fraction, TrimmedLine(read->name) == kPackingName};
            return false;
        });
        return progress;
    }

    String LastBagiCiLine(StringView text) {
        String last;
        ForEachLineBackwards(text, [&last](StringView line) {
            last = Utf8::OneLineText(line, kMaxLineBytes);
            return false;
        });
        return last;
    }

}  // namespace BECore
