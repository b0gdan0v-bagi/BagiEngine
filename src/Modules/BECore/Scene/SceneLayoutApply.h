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
    struct FollowedReference;
    struct PlannedMove;

    /**
     * @brief The model each node of @p layout names among @p files, the virtual paths of the `.glb` files under `assets/`
     *
     * A node names one by `extras.model`, else by its name without the `.001` of a copy in Blender: the path below `assets/models/` without
     * `.glb`, else a file stem only one model has. @p models gets one entry per node, empty where none was found. A node with a mesh or an
     * `extras.model` and no model is added to @p skipped; any other is a group.
     */
    void FindLayoutModels(const LayoutData& layout, Span<const PoolString> files, Vector<PoolString>& models, Vector<LayoutSkip>& skipped);

    /// The nodes below the layout root as an import finds them
    struct SceneLayoutMatch {
        Vector<SceneNode*> matched;  ///< of LayoutData::nodes, null for a node the scene has not
        Vector<SceneNode*> kept;     ///< the authored nodes below the layout root that no node of the file is, parents first
    };

    /**
     * @brief Which authored node below @p root each node of @p layout is: the one of its name, anywhere below
     *
     * Of several, the one under the node that the file's parent matched (@p root for a node without a parent), else the first depth first. A
     * generated node and what is below it are never matched. A null @p root matches nothing.
     */
    [[nodiscard]] SceneLayoutMatch MatchSceneLayout(SceneNode* root, const LayoutData& layout);

    /// The levels below the parent of the layout root that the nodes of @p layout take after the import, the root included: a matched node
    /// takes along what is below it and no node of the file is
    [[nodiscard]] size_t ImportedHeight(const LayoutData& layout, const SceneLayoutMatch& match);

    /**
     * @brief The moves ApplySceneLayout() makes of the matched nodes, for CollectReferencesBrokenByMoves(); a parent it has yet to make is stood
     * in by the nearest node above it that is there
     *
     * @param root The layout root, null when it is to be made: nothing is matched then
     */
    [[nodiscard]] Vector<PlannedMove> LayoutMoves(SceneNode* root, const LayoutData& layout, const SceneLayoutMatch& match);

    /// What an import writes; every new name is in the pool and every model is found before the first change
    struct SceneLayoutImport {
        const LayoutData& layout;
        SceneNode& parent;          ///< of the layout root
        SceneNode* root = nullptr;  ///< the layout root; null when it is to be made
        PoolString rootName;
        Span<SceneNode* const> matched;  ///< SceneLayoutMatch::matched
        Span<const PoolString> names;    ///< of LayoutData::nodes, empty for a matched one, which keeps its name
        Span<const PoolString> models;   ///< of LayoutData::nodes, empty for a node with none
        /// What CollectReferencesBrokenByMoves() answered for LayoutMoves(), written anew once the nodes have moved
        const Vector<FollowedReference>& followed;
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
        Vector<SceneNode*> updated;    ///< the matched nodes that were moved or written
        Vector<LayoutSkip> skipped;    ///< the components matched nodes keep that the file no longer gives them
        Vector<SceneLayoutTouch> touches;
        bool changed = false;  ///< a step was recorded, or the open group took an edit
        bool complete = true;  ///< false when the history refused a write: what went in stays
    };

    /**
     * @brief Writes a layout into @p scene as one step of @p history labelled @p label, or as part of the group that is open
     *
     * The nodes, their TransformComponent, ModelRendererComponent, Camera3DComponent and light components come out as
     * `.claude/rules/control-scene-api.md` says: a matched node is moved and written, never renamed, and nothing is removed. The caller has
     * checked everything that can refuse the import.
     */
    [[nodiscard]] SceneLayoutChanges ApplySceneLayout(Scene& scene, SceneEditHistory& history, const SceneLayoutImport& import, String label);

}  // namespace BECore
