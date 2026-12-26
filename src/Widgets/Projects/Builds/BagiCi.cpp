#include "BagiCi.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxLineBytes = 300;
        constexpr float kPercent = 100.0f;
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

        /// A line of @p text for the person: one line, cut at a character
        String ShownLine(StringView text) {
            size_t length = std::min(text.size(), kMaxLineBytes);
            while (length < text.size() && length > 0 && (static_cast<uint8_t>(text[length]) & 0xC0) == 0x80) {
                --length;
            }
            String line(text.substr(0, length));
            for (char& symbol : line) {
                if (static_cast<uint8_t>(symbol) < 0x20 || symbol == '\x7F') {
                    symbol = ' ';
                }
            }
            return line;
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
            if (!IsAbsent(object, "engineVersion") && !ReadText(object, "engineVersion", build.engineVersion)) {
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

        /// The root of the report of @p answer when the program says it did what it was asked, else why not
        std::expected<JsonView, String> ReadReport(const BagiCiAnswer& answer, JsonTape& tape) {
            if (answer.report.empty()) {
                String reason = LastBagiCiLine(answer.errorTail);
                if (reason.empty()) {
                    reason = Format("bagi-ci ended with {} and said nothing", answer.exitCode);
                }
                return std::unexpected(std::move(reason));
            }
            if (!tape.Parse(answer.report)) {
                return std::unexpected(String(kUnreadable));
            }
            const JsonView root(tape, 0);
            const Optional<bool> ok = root.IsObject() ? GetParamBool(root, "ok") : std::nullopt;
            if (!ok) {
                return std::unexpected(String(kUnreadable));
            }
            if (!*ok) {
                const Optional<String> error = GetParamString(root, "error");
                return std::unexpected(error && !error->empty() ? ShownLine(*error) : String(kNoReason));
            }
            return root;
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
            const char* variable = SDL_getenv(kBagiCiVariable);
            found.program = FindBagiCi(variable != nullptr ? Optional<String>(String(variable)) : std::nullopt);
            found.looked = true;
        }
        return found.program;
    }

    void SetBagiCiForTests(Optional<String> program) {
        Found() = {true, std::move(program)};
    }

    void ResetBagiCiForTests() {
        Found() = {};
    }

    Vector<String> BuildBagiCiList(StringView program) {
        return {String(program), String("builds"), String("--kind"), String("project"), String("--json")};
    }

    Vector<String> BuildBagiCiGet(StringView program, StringView folder, int64_t build, StringView project) {
        // `--` last but one: the name is the server's and may start with a dash
        return {String(program), String("get"), Format("--into={}", folder), Format("--build={}", build), String("--"), String(project)};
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
        if (!ReadText(*root, "folder", fetched.folder) || !build || !ReadBuild(*build, fetched.build)) {
            return std::unexpected(String(kUnreadable));
        }
        return fetched;
    }

    Optional<float> ParseBagiCiProgress(StringView errorTail) {
        Optional<float> progress;
        ForEachLineBackwards(errorTail, [&progress](StringView line) {
            if (!line.starts_with('[') || !line.ends_with('%')) {
                return true;
            }
            const size_t slash = line.find('/');
            const size_t close = line.find(']');
            // The file name may hold spaces and be garbled by a code page, so only the numbers at both ends are read
            const size_t space = line.rfind(' ');
            if (slash == StringView::npos || close == StringView::npos || space == StringView::npos || slash > close || space < close) {
                return true;
            }
            const Optional<uint32_t> index = StringUtils::ParseNumber<uint32_t>(line.substr(1, slash - 1));
            const Optional<uint32_t> count = StringUtils::ParseNumber<uint32_t>(line.substr(slash + 1, close - slash - 1));
            const Optional<uint32_t> percent = StringUtils::ParseNumber<uint32_t>(line.substr(space + 1, line.size() - space - 2));
            if (!index || !count || !percent || *index == 0 || *index > *count || static_cast<float>(*percent) > kPercent) {
                return true;
            }
            progress = (static_cast<float>(*index - 1) + static_cast<float>(*percent) / kPercent) / static_cast<float>(*count);
            return false;
        });
        return progress;
    }

    String LastBagiCiLine(StringView text) {
        String last;
        ForEachLineBackwards(text, [&last](StringView line) {
            last = ShownLine(line);
            return false;
        });
        return last;
    }

}  // namespace BECore
