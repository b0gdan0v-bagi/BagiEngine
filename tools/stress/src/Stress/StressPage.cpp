#include "StressPage.h"

#ifdef __EMSCRIPTEN__
#include <cstdlib>
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>

// The JavaScript of EM_ASM calls these runtime functions; EM_ASM code does not pull them in by itself
EM_JS_DEPS(bagi_stress_page, "$stringToNewUTF8,$UTF8ToString");
#endif

namespace BECore::Stress {

    Vector<String> StressArgumentsOfQuery(StringView query) {
        constexpr StringView kParameterPrefix = "stress-";
        if (query.starts_with("?")) {
            query.remove_prefix(1);
        }
        Vector<String> arguments;
        for (const StringView part : StringUtils::Split(query, '&')) {
            if (part.starts_with(kParameterPrefix)) {
                arguments.push_back(Format("--{}", part));
            }
        }
        return arguments;
    }

    CommandLine WithPageArguments(const CommandLine& commandLine) {
        CommandLine result = commandLine;
#ifdef __EMSCRIPTEN__
        // The JavaScript makes the copy with malloc
        char* const query = static_cast<char*>(EM_ASM_PTR({ return stringToNewUTF8(window.location.search); }));
        if (query != nullptr) {
            Vector<String> arguments(commandLine.GetArguments().begin(), commandLine.GetArguments().end());
            for (String& argument : StressArgumentsOfQuery(query)) {
                arguments.push_back(std::move(argument));
            }
            result.Set(arguments);
            std::free(query);
        }
#endif
        return result;
    }

    bool ShowOnPage([[maybe_unused]] StringView text) {
#ifdef __EMSCRIPTEN__
        // In the body, so a page that made itself fullscreen (web/shell.html) still shows it, and under the shell's fullscreen button. The game's
        // key handlers sit on the window and would eat the copy shortcut, so the keys of the focused box stop there.
        // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it, and a comma outside parentheses would split it
        // clang-format off
        EM_ASM({
            var box = document.getElementById("bagi-stress-result");
            if (!box) {
                box = document.createElement("pre");
                box.id = "bagi-stress-result";
                box.tabIndex = -1;
                box.style.cssText = "position:fixed;left:8px;right:8px;bottom:8px;max-height:70%;overflow:auto;z-index:9;margin:0;padding:12px;"
                    + "border-radius:8px;background:rgba(16,17,20,0.92);color:#fff;font:14px/1.4 monospace;white-space:pre-wrap;"
                    + "overflow-wrap:anywhere;user-select:text;-webkit-user-select:text";
                "keydown keyup keypress mouseup".split(" ").forEach(function (name) {
                    box.addEventListener(name, function (event) {
                        event.stopPropagation();
                    });
                });
                document.body.appendChild(box);
            }
            box.textContent = UTF8ToString($0, $1) + "\n\n" + navigator.userAgent;
        }, text.data(), static_cast<int>(text.size()));
        // clang-format on
        return true;
#else
        return false;
#endif
    }

}  // namespace BECore::Stress
