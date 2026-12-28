#pragma once

#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <Physics/Internal/PhysicsRules.h>

namespace BECore {

    /// Appends to @p frame the nodes from below @p top, which is null for all of them, down to @p node, the outermost first
    template <typename TFrame>
    bool ComposeChain(const SceneNode* node, const SceneNode* top, TFrame& frame, bool (*append)(const SceneNode&, TFrame&)) {
        return node == nullptr || node == top || (ComposeChain(node->GetParent(), top, frame, append) && append(*node, frame));
    }

    /// The frame of that chain; empty where @p append refuses a node or the product of the scales is outside what a world takes
    template <typename TFrame>
    [[nodiscard]] Optional<TFrame> ComposeFrame(const SceneNode* node, const SceneNode* top, bool (*append)(const SceneNode&, TFrame&)) {
        TFrame frame;
        if (!ComposeChain(node, top, frame, append) || !(frame.scale >= PhysicsLimits::kMinScale && frame.scale <= PhysicsLimits::kMaxScale)) {
            return {};
        }
        return frame;
    }

}  // namespace BECore
