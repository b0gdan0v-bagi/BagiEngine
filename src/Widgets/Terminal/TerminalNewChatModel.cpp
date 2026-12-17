#include "TerminalNewChatModel.h"

#include <BECore/Utils/ChildProcess.h>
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

    void TerminalNewChatModel::Open() {
        if (!_settingsFileSet) {
            const Path folder = EditorUserDirectory();
            _settingsFile = folder.Empty() ? Path() : folder / kTerminalSettingsFile;
        }
        const TerminalLauncherKind last = LoadTerminalSettings(_settingsFile).launcher;
        const auto find = [this](StringView program) { return _finder ? _finder(program) : FindProgram(program); };
        _view.launchers.clear();
        for (const TerminalLauncherInfo& info : DescribeTerminalLaunchers(FunctionRef<Optional<String>(StringView)>(find))) {
            TerminalNewChatRow row;
            row.key = String(GetTerminalLauncherKey(info.kind));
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
        const Optional<TerminalLauncherKind> kind = FindTerminalLauncherByKey(key);
        _view.open = false;
        if (!kind) {
            EditorToastEvent::Emit(ToastLevel::Warning, kUnknownProgramText);
            return;
        }
        TerminalChatRequestEvent::Emit(*kind);
    }

}  // namespace BECore
