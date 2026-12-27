#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * The value of the environment variable @p name as the process holds it now, as UTF-8; nullopt when it is unset or empty.
     * Not `SDL_getenv`, which answers from a copy of its own that does not see a change the C runtime or the OS was told of later.
     */
    [[nodiscard]] Optional<String> ReadEnvironmentVariable(const char* name);

}  // namespace BECore
