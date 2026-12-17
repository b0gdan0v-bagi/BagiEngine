#pragma once

#include <CoreSDL/SDLWindowConfig.h>

namespace BECore {

    /**
     * @brief `SDLWindowConfig.xml` as the editor opens it: `<root><window .../></root>`
     *
     * `SDLMainWindow` reads the file by hand (`BeginObject("window")`); this mirror only lets the editor's `doc_*` methods reach it. It is no
     * cooker: a cooked `.bin` would replace the XML that the window reads.
     */
    struct SDLWindowFile {
        BE_CLASS(SDLWindowFile)

        BE_REFLECT_FIELD SDLWindowConfig window;
    };

}  // namespace BECore
