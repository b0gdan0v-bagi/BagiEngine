#include "TerminalNewChatModel.h"

#include <Generated/TerminalNewChatModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Terminal/TerminalChatEvents.h>
#include <Widgets/Terminal/TerminalSettings.h>

namespace BECore {

    namespace {

        constexpr StringView kLastUsedNote = "last used";
        constexpr StringView kUnknownProgramText = "That program is not one a chat can run";

    }  // namespace

    TypedRef TerminalNewChatModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void TerminalNewChatModel::SetProgramFinder(ProgramFinder finder) {
        _finder = std::move(finder);
    }

    void TerminalNewChatModel::SetSettingsFile(Path file) {
        _settingsFile = std::move(file);
        _settingsFileSet = true;
    }

    bool TerminalNewChatModel::RunCommand(StringView id, StringView argument) {
        const PoolString newChat = EditorCommandIds::kTerminalNewChat;
        const PoolString startChat = EditorCommandIds::kTerminalStartChat;
        const PoolString cancel = EditorCommandIds::kTerminalNewChatCancel;
        if (id == newChat.ToStringView()) {
            Open();
        } else if (id == startChat.ToStringView()) {
            StartChat(argument);
        } else if (id == cancel.ToStringView()) {
            _view.open = false;
        } else {
            return false;
        }
        return true;
    }

    void TerminalNewChatModel::RefreshAgents() {
        if (!_settingsFileSet) {
            const Path folder = EditorUserDirectory();
            _settingsFile = folder.Empty() ? Path() : folder / kTerminalSettingsFile;
        }
        EditorAgentCatalog::GetInstance().Refresh(_settingsFile.Empty() ? Path() : _settingsFile.Parent() / kEditorAgentsFileName);
    }

    void TerminalNewChatModel::Open() {
        RefreshAgents();
        const PoolString last = LoadTerminalSettings(_settingsFile).launcher;
        const auto find = [this](StringView program) { return _finder ? _finder(program) : FindTerminalProgram(program); };
        _view.launchers.clear();
        for (const TerminalLauncherInfo& info : DescribeTerminalLaunchers(EditorAgentCatalog::GetInstance().GetAgents(), FunctionRef<Optional<String>(StringView)>(find))) {
            TerminalNewChatRow row;
            row.key = String(info.kind.ToStringView());
            row.label = String(GetTerminalLauncherLabel(info.kind));
            row.available = info.available;
            row.whyNot = info.whyNot;
            if (info.kind == last) {
                row.note = String(kLastUsedNote);
            }
            _view.launchers.push_back(std::move(row));
        }
        _view.open = true;
    }

    void TerminalNewChatModel::StartChat(StringView key) {
        _view.open = false;
        // A client may start a chat without the dialog having opened
        RefreshAgents();
        if (key == EditorAgentKeys::shell.View()) {
            TerminalChatRequestEvent::Emit(EditorAgentKeys::shell);
            return;
        }
        // The list's own key, so that a text of the caller is never interned
        const EditorAgent* const agent = EditorAgentCatalog::GetInstance().Find(key);
        if (agent == nullptr) {
            EditorToastEvent::Emit(ToastLevel::Warning, kUnknownProgramText);
            return;
        }
        TerminalChatRequestEvent::Emit(agent->key);
    }

}  // namespace BECore
