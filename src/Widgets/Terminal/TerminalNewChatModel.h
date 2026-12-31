#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Terminal/TerminalLaunchers.h>

namespace BECore {

    /// A program of the "New chat" dialog's table: the Shell or an agent of the list
    struct TerminalNewChatRow {
        BE_CLASS(TerminalNewChatRow)

        /// The argument of `terminal.startChat`: the agent's key, or `EditorAgentKeys::shell`
        BE_REFLECT_FIELD String key;
        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD bool available = true;
        /// The tooltip of the row's button: why the program cannot start, empty when it can
        BE_REFLECT_FIELD String whyNot;
        /// "last used" on the row of the last pick, else empty
        BE_REFLECT_FIELD String note;
    };

    struct TerminalNewChatView {
        BE_CLASS(TerminalNewChatView)

        /// The `open` of the popup
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD Vector<TerminalNewChatRow> launchers;
    };

    /**
     * @brief The model of the "New chat" dialog (`config/panels/NewChatPanel.xml`, a `Dialogs` host): the programs a chat can run, no ImGui
     *
     * `terminal.newChat` opens it, reads the agent list (`EditorAgentCatalog`, the person's file beside `terminal.json`) and looks the programs up once (`FindTerminalProgram`: a missing one is greyed
     * with its reason as the tooltip) and reads the last pick from `terminal.json`; `terminal.startChat` (argument: a launcher key) closes it and emits `TerminalChatRequestEvent`,
     * `terminal.newChatCancel` (also the popup's `closeCommand`) closes it. The dialog makes no chat and writes nothing: `TerminalChatsWidget` answers the event and remembers the pick.
     */
    class TerminalNewChatModel : public IPanelModel {
        BE_CLASS(TerminalNewChatModel)
    public:
        using ProgramFinder = MoveOnlyFunction<Optional<String>(StringView)>;

        [[nodiscard]] TypedRef GetObject() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Looks programs up through @p finder instead of `FindTerminalProgram` (a test)
        void SetProgramFinder(ProgramFinder finder);
        /// Reads the last pick from @p file instead of the editor's `terminal.json`, and the person's agents from beside it (a test); an empty path reads neither
        void SetSettingsFile(Path file);

        [[nodiscard]] const TerminalNewChatView& GetView() const {
            return _view;
        }

    private:
        void Open();
        void StartChat(StringView key);
        /// Settles which `terminal.json` this is and reads the agent list with the person's file beside it
        void RefreshAgents();

        TerminalNewChatView _view;
        ProgramFinder _finder;
        Path _settingsFile;
        bool _settingsFileSet = false;
    };

}  // namespace BECore
