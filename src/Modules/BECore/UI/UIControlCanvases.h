#pragma once

#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UICanvasWalk.h>

namespace BECore {

    /// A canvas the UI methods of the control API look at, with the name of its node. The canvas is held: a click may destroy its node
    struct CanvasEntry {
        PoolString node;
        IntrusivePtr<UICanvasComponent> canvas;
    };

    /// Every canvas of a subtree with its node's name: a node hidden in the editor is listed too, the control API answers what the game has
    inline void CollectCanvases(const SceneNode& node, Vector<CanvasEntry>& out) {
        WalkUICanvases(node, [](const SceneNode&) { return false; }, [&out](const SceneNode& owner, IntrusivePtr<UICanvasComponent> canvas) { out.push_back({owner.GetName(), std::move(canvas)}); });
    }

}  // namespace BECore
