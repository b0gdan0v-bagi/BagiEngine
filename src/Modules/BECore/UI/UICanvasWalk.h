#pragma once

#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    /// Hands @p visit every canvas of the subtree of @p node with its node, in the order of the scene: a node, then its children. A node @p skip answers true for is left out with its subtree.
    /// The editor's overlays and the control API share it, so both list canvases in the same order
    inline void WalkUICanvases(const SceneNode& node, FunctionRef<bool(const SceneNode&)> skip, FunctionRef<void(const SceneNode&, IntrusivePtr<UICanvasComponent>)> visit) {
        if (skip(node)) {
            return;
        }
        if (auto canvas = node.GetComponent<UICanvasComponent>()) {
            visit(node, std::move(canvas));
        }
        for (const auto& child : node.GetChildren()) {
            WalkUICanvases(*child, skip, visit);
        }
    }

}  // namespace BECore
