#include "SceneHistoryPanelModel.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Generated/SceneHistoryPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    namespace {

        constexpr StringView kStartLabel = "Before the oldest step";
        constexpr StringView kCurrentMark = "Current";
        constexpr StringView kUndoneMark = "Undone";

        void Assign(String& out, StringView text) {
            out.assign(text.data(), text.size());
        }

        bool IsRemoteMode() {
            return RemoteSessionRegistry::GetInstance().GetRemote() != nullptr;
        }

    }  // namespace

    TypedRef SceneHistoryPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void SceneHistoryPanelModel::Update() {
        const bool isRemote = IsRemoteMode();
        if (CoreManager::GetSceneEditHistory().GetSteps().Version() != _builtVersion || isRemote != _builtRemote) {
            RebuildView(isRemote);
        }
    }

    bool SceneHistoryPanelModel::RunCommand(StringView id, StringView argument) {
        if (id != EditorCommandIds::kHistoryJump.View()) {
            return false;
        }
        JumpTo(argument);
        return true;
    }

    void SceneHistoryPanelModel::JumpTo(StringView argument) {
        const Optional<size_t> position = StringUtils::ParseNumber<size_t>(argument);
        SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (!position || scene == nullptr || IsRemoteMode()) {
            return;
        }
        // A step that no longer fits the scene is dropped by the history, which says so in the log
        CoreManager::GetSceneEditHistory().JumpTo(*scene, *position);
    }

    void SceneHistoryPanelModel::RebuildView(bool isRemote) {
        const CommandHistory& steps = CoreManager::GetSceneEditHistory().GetSteps();
        const size_t count = steps.GetStepCount();
        _view.hasRows = count > 0;
        _view.rows.resize(count > 0 ? count + 1 : 0);
        for (size_t position = 0; position < _view.rows.size(); ++position) {
            SceneHistoryRow& row = _view.rows[position];
            const bool isCurrent = position == steps.GetPosition();
            const bool isUndone = position > steps.GetPosition();
            Assign(row.label, position == 0 ? kStartLabel : steps.GetLabel(position - 1));
            Assign(row.mark, isCurrent ? kCurrentMark : (isUndone ? kUndoneMark : StringView{}));
            row.position.clear();
            AppendFormat(row.position, "{}", position);
            row.canJump = !isCurrent && !isRemote;
            row.style = isUndone ? PanelTextStyle::Disabled : PanelTextStyle::Normal;
        }
        _builtVersion = steps.Version();
        _builtRemote = isRemote;
    }

}  // namespace BECore
