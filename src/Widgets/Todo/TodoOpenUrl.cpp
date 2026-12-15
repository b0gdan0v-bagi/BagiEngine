#include "TodoOpenUrl.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>

namespace BECore {

    String OpenTodoUrl(StringView url) {
        const String text(url.data(), url.size());
        return SDL_OpenURL(text.c_str()) ? String() : Format("The page could not be opened: {}", SDL_GetError());
    }

}  // namespace BECore
