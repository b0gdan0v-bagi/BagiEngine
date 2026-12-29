#include "SceneNodeJump.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>

namespace BECore {

    bool JumpToSceneNode(Scene* scene, uint64_t runtimeId, StringView name) {
        const SceneNode* const node = scene != nullptr ? FindNodeByRuntimeId(scene->GetRootNode(), runtimeId) : nullptr;
        if (node == nullptr) {
            const String subject = name.empty() ? String("The node") : Format("The node '{}'", name);
            EditorToastEvent::Emit(ToastLevel::Warning, Format("{} is no longer in the scene", subject));
            return false;
        }
        SelectSceneNodeRequestEvent::Emit(scene, node);
        IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        PhoneLayoutModel* const pages = host != nullptr ? host->GetPhonePages() : nullptr;
        if (pages != nullptr && IsPagedLayout(GetActiveEditorLayout())) {
            pages->NotifyOpened(EditorPanelIds::kSceneEditor);
        }
        return true;
    }

}  // namespace BECore
