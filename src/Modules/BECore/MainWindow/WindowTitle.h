#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// The title of the engine's own window when no game names it
    inline constexpr StringView kEngineWindowTitle = "BagiEngine";

    /// The suffix of the title in the editor: "<Game> — BagiEngine Editor" (the dash is U+2014)
    inline constexpr StringView kEditorWindowTitle = "BagiEngine Editor";

    /**
     * @brief The title of the main window.
     *
     * Editor mode: "<Game> — BagiEngine Editor", or "BagiEngine Editor" with no game.
     * Game mode: @p configTitle when the game's own SDLWindowConfig sets one, else the game's name, else "BagiEngine".
     *
     * @param configTitle the `title` of SDLWindowConfig (empty when the config sets none)
     * @param gameName GetName() of the game the program is on, running or not (empty when there is none)
     * @param editorMode the editor run mode is on
     */
    String ComposeWindowTitle(StringView configTitle, StringView gameName, bool editorMode);

}  // namespace BECore
