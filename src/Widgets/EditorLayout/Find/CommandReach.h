#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelControlSurface.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    /// The rows only a chat window runs, on its own model: an event of one, sent by anybody else, reaches nobody
    [[nodiscard]] Span<const PoolString> GetChatWindowCommands();

    /// A row whose button C++ draws, so no asset says when it can be pressed: it does something only while that panel is open
    struct CodeButtonCommand {
        PoolString command;
        StringView panel;  ///< the config name of the panel asset
    };

    [[nodiscard]] Span<const CodeButtonCommand> GetCodeButtonCommands();

    /**
     * @brief Whether a person who picks a command from a list now would see it do something
     *
     * Reads the host (`EditorHost.h`), the panels (`PanelControlRegistry`) and the app's documents as they stand, so an answer is good only for now. Allocates:
     * a caller asks when a list opens, not every frame. Main thread only.
     */
    class CommandReach {
    public:
        /**
         * False for `view.commandPalette`, the list itself; for a row the host does not offer; for one that needs an argument; for the two tables above, the second
         * while its panel is closed; for a command of a document kind with no document of that kind open; and for a row the panel assets name as a button or an item
         * when no open panel draws one that can be pressed now. Any other row, a panel's own `command` among them, can run.
         */
        [[nodiscard]] bool CanRun(const EditorCommand& command);

    private:
        [[nodiscard]] bool IsPressable(StringView commandId);

        PanelControlSurface _surface;
    };

}  // namespace BECore
