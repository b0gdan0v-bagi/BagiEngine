#include "TempName.h"

#include <BECore/Utils/Environment.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

namespace BECore {

    Path SystemTempFolder() {
        for (const char* name : {"TMPDIR", "TEMP", "TMP"}) {
            if (const Optional<String> value = ReadEnvironmentVariable(name)) {
                return Path(*value);
            }
        }
#if defined(SDL_PLATFORM_WINDOWS)
        return {};
#else
        return Path(StringView("/tmp"));
#endif
    }

    String UniqueName() {
        static const String processTag = Format("{:x}{:x}{:x}", SDL_GetPerformanceCounter(), SDL_GetTicksNS(), SDL_rand_bits());
        static std::atomic<uint32_t> counter{0};
        return Format("{}.{}", processTag, counter.fetch_add(1));
    }

}  // namespace BECore
