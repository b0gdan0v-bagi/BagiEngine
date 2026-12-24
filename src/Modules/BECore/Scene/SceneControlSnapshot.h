#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Scene/SceneControl.h>
#include <cstddef>
#include <expected>
#include <limits>

namespace BECore {

    class IComponent;
    class SceneNode;

    namespace SceneSnapshotLimits {
        /// The `depth` of a snapshot that cuts nothing
        inline constexpr size_t kAllLevels = std::numeric_limits<size_t>::max();
        /// The longest `snapshot` value `scene_snapshot` answers, in bytes: a request that sends it back has room left for its envelope and a client's spacing
        inline constexpr size_t kMaxBytes = 768 * 1024;
        /// The deepest nesting of that value: a request holds it inside itself and its `params`
        inline constexpr size_t kMaxNesting = ControlService::kMaxRequestDepth - 2;
    }  // namespace SceneSnapshotLimits

    /**
     * @brief Writes the snapshot entry of @p node as one value of @p writer: the node and what is below it as a save would keep it, with runtime ids
     *
     * Generated descendants and the fields a component does not save are left out; @p node itself is written even when it is generated. The shape:
     * `.claude/rules/control-scene-api.md`. No byte or request limit applies, only the depth of the writer. It allocates, so it is never a per-frame path.
     *
     * @param depth Levels below @p node to write; 0 is the node alone
     * @return True when children were left out by @p depth. After an error the text of @p writer is half written and to be thrown away: `snapshot_too_large`
     * for a tree the writer cannot nest, `internal_error` for a field whose name a snapshot entry uses itself
     */
    [[nodiscard]] std::expected<bool, ControlError> WriteSceneNodeSnapshot(JsonWriter& writer, const SceneNode& node, size_t depth = SceneSnapshotLimits::kAllLevels);

    /// WriteSceneNodeSnapshot() for the root of a scene, whose entry is its `children` alone
    [[nodiscard]] std::expected<bool, ControlError> WriteSceneRootSnapshot(JsonWriter& writer, const SceneNode& root, size_t depth = SceneSnapshotLimits::kAllLevels);

    /// The entry of @p component alone, as it stands in the entry of its node; false for one the writer cannot nest or that saves a field named `type`
    [[nodiscard]] bool WriteSceneComponentSnapshot(JsonWriter& writer, const IComponent& component);

    /**
     * @brief Registers the control API method `scene_snapshot`: a node of the active scene, or the whole scene, as exact JSON.
     *
     * Shape, limits and codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handler.
     */
    void RegisterSceneSnapshotControl(ControlService& service, SceneProvider activeScene);

}  // namespace BECore
