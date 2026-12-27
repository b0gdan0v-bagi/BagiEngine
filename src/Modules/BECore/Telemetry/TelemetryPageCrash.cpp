#include "TelemetryPageCrash.h"

#ifdef __EMSCRIPTEN__
#include <cstdlib>
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>

EM_JS_DEPS(bagi_telemetry_crash, "$UTF8ToString,$stringToNewUTF8");
#endif

namespace BECore::Detail {

    // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it (it splits === into == =)
    // clang-format off
    void ArmPageCrashes([[maybe_unused]] StringView runHeader) {
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (window.bagiWebCrash) {
                window.bagiWebCrash.arm(UTF8ToString($0, $1));
            }
        }, runHeader.data(), static_cast<int>(runHeader.size()));
#endif
    }

    void DisarmPageCrashes() {
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (window.bagiWebCrash) {
                window.bagiWebCrash.disarm();
            }
        });
#endif
    }

    void MutePageCrashes() {
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (window.bagiWebCrash) {
                window.bagiWebCrash.mute();
            }
        });
#endif
    }

    Optional<String> OldestPageCrash() {
#ifdef __EMSCRIPTEN__
        char* const text = static_cast<char*>(EM_ASM_PTR({
            return stringToNewUTF8(window.bagiWebCrash ? window.bagiWebCrash.oldest() : "");
        }));
        String report(text != nullptr ? text : "");
        std::free(text);  // the JavaScript made the copy with malloc
        if (!report.empty()) {
            return report;
        }
#endif
        return std::nullopt;
    }

    bool RemoveOldestPageCrash() {
#ifdef __EMSCRIPTEN__
        return EM_ASM_INT({
            return window.bagiWebCrash && window.bagiWebCrash.removeOldest() ? 1 : 0;
        }) != 0;
#else
        return false;
#endif
    }
    // clang-format on

}  // namespace BECore::Detail
