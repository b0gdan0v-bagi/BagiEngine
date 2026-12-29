#include "FindJump.h"

#include <BECore/GameManager/CoreManager.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/SceneNodeJump.h>

namespace BECore {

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
                JumpToSceneNode(CoreManager::FindActiveScene(), key.node, key.name.ToStringView());
                break;
            case FindKind::File:
                AssetRevealRequestEvent::Emit(key.name);
                break;
        }
    }

}  // namespace BECore
