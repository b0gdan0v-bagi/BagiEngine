#pragma once

#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/SceneEditor/ComponentBaseline.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IComponent;
    class NodeFileImages;
    class Scene;
    class SceneNode;

    /**
     * @brief The node file side of the inspector: the section "Prefab overrides" of a node at or below an instance, and the prefab as the baseline of the
     * fields of the components it has. It changes nothing while a frame draws: a click waits for Apply(). Main thread only
     *
     * A frame calls Inspect(), then draws, then Apply(). A settled frame allocates nothing. It holds the prefabs of InstanceOverrides, objects of the types
     * of a game, so it is a member of its widget.
     */
    class PrefabOverridesInspector final : public ComponentBaseline {
    public:
        /// @p images are those the instances were made from; they outlive this
        explicit PrefabOverridesInspector(NodeFileImages& images);

        /// Ahead of what a frame draws of @p node: takes how it stands to the node files and what it overrides. Drops a click that was not applied
        void Inspect(SceneNode& node);

        /// Whether the node file has @p component, of the inspected node: it is then the baseline of its fields
        [[nodiscard]] bool IsOfPrefab(const IComponent& component) const;

        /**
         * @brief Draws the section into the current window; nothing for a node under no instance and for a generated one. Needs a frame in progress
         *
         * The header's item label ends with `##prefab_overrides`, the button of the i-th row with `##revert_override<i>`, "Revert all" with
         * `##revert_all_overrides`. Under `BeginDisabled` the whole section is disabled.
         */
        void DrawSection();

        /// Whether a click waits for Apply()
        [[nodiscard]] bool HasRequest() const {
            return _requested.has_value() || _allRequested;
        }

        /// Whether Apply() may remove objects of the tree below the inspected node or make them anew
        [[nodiscard]] bool RequestChangesTree() const;

        /// Takes back, as one step of the scene edit history, what was clicked since Inspect() of @p node, a node of @p scene
        void Apply(Scene& scene, SceneNode& node);

        /// The saved fields of a component of the inspected node that its list of overrides names; the span is valid until the next call of this or of Inspect()
        Span<const ComponentFieldDifference> Compare(IComponent& component) override;

        /// Only notes the field, which Apply() takes back as the button of its row would. False for one that is not listed or cannot be written
        bool Reset(IComponent& component, StringView field) override;

    private:
        /// What the section shows of one item beside its label
        struct Row {
            String value;  ///< of a field in the prefab, as one line
            String tooltip;
        };

        /// The item of the field of this serialized name of @p component, of the inspected node
        [[nodiscard]] Optional<size_t> FindFieldItem(const IComponent& component, StringView field) const;
        void ComposeRows();

        InstanceOverrides _overrides;
        Span<const InstanceOverride> _items;  // of the inspected node, good until Apply()
        Vector<Row> _rows;                    // by the place of the item
        Vector<ComponentFieldDifference> _differences;
        Optional<size_t> _requested;  // the item whose revert was clicked
        uint64_t _node = 0;           // the runtime id of the inspected node
        uint64_t _version = 0;        // of the list `_rows` were made of
        PoolString _ref;              // the node file of the base of the inspected node
        InstancePlaceKind _place = InstancePlaceKind::Outside;
        bool _allRequested = false;
        bool _canRevertAll = false;
    };

}  // namespace BECore
