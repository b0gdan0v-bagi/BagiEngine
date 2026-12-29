#include "TodoText.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Utils/AsciiText.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr StringView kHomeVariable = "HOME";
        constexpr StringView kWindowsHomeVariable = "USERPROFILE";
        constexpr StringView kHomePrefix = "~/";
        constexpr char kReplacementForControl = ' ';

    }  // namespace

    String OneLineTodoText(StringView text, size_t limit) {
        String line(CutTodoText(text, limit));
        for (char& symbol : line) {
            if (AsciiText::IsControl(symbol)) {
                symbol = kReplacementForControl;
            }
        }
        return line;
    }

    void ReadTodoString(JsonView object, StringView key, String& out, size_t limit) {
        const Optional<JsonView> found = FindParam(object, key);
        if (!found || !found->IsString()) {
            return;
        }
        String text;
        found->ReadText(text);
        out = String(CutTodoText(text, limit));
    }

    void ReadTodoLine(JsonView object, StringView key, String& out, size_t limit) {
        const Optional<JsonView> found = FindParam(object, key);
        if (!found || !found->IsString()) {
            return;
        }
        String text;
        found->ReadText(text);
        out = OneLineTodoText(text, limit);
    }

    TodoEnvironment::TodoEnvironment(std::initializer_list<StringView> names) {
        for (const StringView name : names) {
            Read(name);
        }
        Read(kHomeVariable);
        Read(kWindowsHomeVariable);
    }

    StringView TodoEnvironment::operator()(StringView name) const {
        const auto found = _values.find(String(name));
        return found == _values.end() ? StringView() : StringView(found->second);
    }

    void TodoEnvironment::Read(StringView name) {
        if (const char* value = SDL_getenv(String(name).c_str())) {
            _values[String(name)] = value;
        }
    }

    StringView TodoHomeFolder(FunctionRef<StringView(StringView)> variable) {
        const StringView posix = variable(kHomeVariable);
        return posix.empty() ? variable(kWindowsHomeVariable) : posix;
    }

    Path ExpandTodoHome(StringView path, StringView home) {
        if (path.starts_with(kHomePrefix) && !home.empty()) {
            return Path(home) / path.substr(kHomePrefix.size());
        }
        return Path(path);
    }

}  // namespace BECore
