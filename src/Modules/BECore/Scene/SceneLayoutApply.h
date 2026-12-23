#pragma once

#include <BECore/Model/GltfLayout.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class Scene;
    class SceneEditHistory;
    class SceneNode;

    /**
     * @brief The model each node of @p layout names among @p files, the virtual paths of the `.glb` files under `assets/`
     *
     * A node names one by `extras.model`, else by its name without the `.001` of a copy in Blender: the path below `assets/models/` without
     * `.glb`, else a file stem only one model has. @p models gets one entry per node, empty where none was found. A node with a mesh or an
     * `extras.model` and no model is added to @p skipped; any other is a group.
     */
    void FindLayoutModels(const LayoutData& layout, Span<const PoolString> files, Vector<PoolString>& models, Vector<LayoutSkip>& skipped);

    /// The levels of the tree of @p layout: 0 without a node
    [[nodiscard]] size_t LayoutHeight(const LayoutData& layout);

    /// What an import writes; every name is in the pool and every model is found before the first change
    struct SceneLayoutImport {
        const LayoutData& layout;
        SceneNode& parent;          ///< of the layout root
        SceneNode* root = nullptr;  ///< the layout root; null when it is to be made
        PoolString rootName;
        Span<const PoolString> names;   ///< of LayoutData::nodes
        Span<const PoolString> models;  ///< of LayoutData::nodes, empty for a node with none
    };

    /// A write of an import, for the touch record: of the node as a whole when `component` is empty
    struct SceneLayoutTouch {
        uint64_t node = 0;
        StringView component;  ///< static storage
        StringView field;      ///< static storage
    };

    /// What an import did
    struct SceneLayoutChanges {
        IntrusivePtr<SceneNode> root;  ///< the layout root
        Vector<SceneNode*> added;      ///< parents first
        Vector<SceneNode*> updated;
        Vector<SceneNode*> kept;
        Vector<SceneLayoutTouch> touches;
        bool changed = false;  ///< a step was recorded, or the open group took an edit
        bool complete = true;  ///< false when the history refused a write: what went in stays
    };

    /**
     * @brief Writes a layout into @p scene as one step of @p history labelled @p label, or as part of the group that is open
     *
     * The nodes, their TransformComponent, ModelRendererComponent, Camera3DComponent and light components come out as
     * `.claude/rules/control-scene-api.md` says. The caller has checked everything that can refuse the import.
     */
    [[nodiscard]] SceneLayoutChanges ApplySceneLayout(Scene& scene, SceneEditHistory& history, const SceneLayoutImport& import, String label);

}  // namespace BECore
