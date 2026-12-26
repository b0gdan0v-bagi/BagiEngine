#include "FindJump.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>

namespace BECore {

    namespace {

        void JumpToNode(const FindKey& key) {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
            const SceneNode* const node = scene != nullptr ? FindNodeByRuntimeId(scene->GetRootNode(), key.node) : nullptr;
            if (node == nullptr) {
                EditorToastEvent::Emit(ToastLevel::Warning, Format("The node '{}' is no longer in the scene", key.name.ToStringView()));
                return;
            }
            SelectSceneNodeRequestEvent::Emit(scene, node);
            IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
            PhoneLayoutModel* const pages = host != nullptr ? host->GetPhonePages() : nullptr;
            if (pages != nullptr && IsPagedLayout(GetActiveEditorLayout())) {
                pages->NotifyOpened(EditorPanelIds::kSceneEditor);
            }
        }

    }  // namespace

    void JumpToFound(const FindKey& key, FunctionRef<void(PoolString)> showPanel) {
        switch (key.kind) {
            case FindKind::Panel:
                if (IsPagedLayout(GetActiveEditorLayout())) {
                    EditorCommandEvent::Emit(EditorCommandIds::kPhoneOpen, String(key.name.ToStringView()));
                } else {
                    showPanel(key.name);
                }
                break;
            case FindKind::Scene:
                EditorCommandEvent::Emit(EditorCommandIds::kSceneOpen, String(key.name.ToStringView()));
                break;
            case FindKind::Command:
                EditorCommandEvent::Emit(key.name);
                break;
            case FindKind::Node:
                JumpToNode(key);
                break;
            case FindKind::File:
                AssetRevealRequestEvent::Emit(key.name);
                break;
        }
    }

}  // namespace BECore
