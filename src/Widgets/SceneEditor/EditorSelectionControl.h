#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <cstdint>

namespace BECore {

    class ControlService;
    class SceneNode;

    // The answer of `editor_selection` is written from a `SceneSelectionRead` the handler keeps until the reply is written, so its texts are views into it

    /// A node of `editor_selection`
    struct EditorSelectionNodeAnswer {
        BE_CLASS(EditorSelectionNodeAnswer)

        /// The type names of its components, in their order
        BE_REFLECT_FIELD ArenaVector<TextView> components;
        /// `SceneNode::GetRuntimeId()`: names the node when no path can
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD TextView name;
        /// Absent for a node no path names (the scene root, a node past the limits of a path)
        BE_REFLECT_FIELD Optional<TextView> path;
    };

    /// The canvas element selected in the "UI elements" section of the primary node
    struct EditorSelectionUIElementAnswer {
        BE_CLASS(EditorSelectionUIElementAnswer)

        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD TextView node;
    };

    struct EditorSelectionAnswer {
        BE_CLASS(EditorSelectionAnswer)

        /// Every selected node, also those `nodes` leaves out
        BE_REFLECT_FIELD uint64_t count = 0;
        /// In selection order, the primary last
        BE_REFLECT_FIELD ArenaVector<EditorSelectionNodeAnswer> nodes;
        /// The path of the primary node, absent without a selection or when no path names it
        BE_REFLECT_FIELD Optional<TextView> primary;
        BE_REFLECT_FIELD TextView scene;
        /// True when `count` is more than the nodes listed
        BE_REFLECT_FIELD bool truncated = false;
        BE_REFLECT_FIELD Optional<EditorSelectionUIElementAnswer> uiElement;
    };

    /// @p node as a reader of the selection needs it; its path is the one of `scene_tree` (`SceneNodePath.h`), empty when none names it
    [[nodiscard]] SceneSelectedNode DescribeSelectedNode(const SceneNode& node);

    /**
     * @brief Registers `editor_selection` on @p service (`.claude/rules/control-editor-api.md`)
     *
     * It reads the Scene Editor through `SceneEditorHostRegistry` at each call, and answers an empty selection when there is none. The owner of the registration ends it with
     * `UnregisterEditorSelectionControl`.
     */
    void RegisterEditorSelectionControl(ControlService& service);

    void UnregisterEditorSelectionControl(ControlService& service);

}  // namespace BECore
