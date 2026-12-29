#include "TodoText.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Utils/Environment.h>

namespace BECore {

    namespace {

        constexpr StringView kHomeVariable = "HOME";
        constexpr StringView kWindowsHomeVariable = "USERPROFILE";

    }  // namespace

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
        out = Utf8::OneLineText(text, limit);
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
        const String key(name);
        if (Optional<String> value = ReadEnvironmentVariable(key.c_str())) {
            _values[key] = std::move(*value);
        }
    }

}  // namespace BECore
