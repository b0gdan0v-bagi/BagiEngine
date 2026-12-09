#pragma once

#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/ComponentBaseline.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ContentDocuments;
    class IComponent;
    class NodeFileImages;
    class NodeFileSync;
    class Scene;
    class SceneNode;

    /// What a toast says of one ApplyToPrefab(): its level and one line
    struct PrefabApplyToast {
        ToastLevel level = ToastLevel::Success;
        String text;
    };

    /**
     * @brief The node file side of the inspector: the section "Prefab overrides" of a node at or below an instance, and the prefab as the baseline of the
     * fields of the components it has. It changes nothing while a frame draws: a click waits for Apply(). Main thread only
     *
     * A frame calls Inspect(), then draws, then Apply(). A settled frame allocates nothing. It holds the prefabs of InstanceOverrides, objects of the types
     * of a game, so it is a member of its widget.
     */
    class PrefabOverridesInspector final : public ComponentBaseline {
    public:
        /// @p images are those the instances were made from, @p documents hold the node files an Apply writes and @p sync makes the instances follow them; they outlive this
        PrefabOverridesInspector(NodeFileImages& images, ContentDocuments& documents, NodeFileSync& sync);

        /// Ahead of what a frame draws of @p node: takes how it stands to the node files and what it overrides. Drops a click that was not applied, and the records of
        /// an apply that was made in another scene than the node's
        void Inspect(SceneNode& node);

        /// Whether the node file has @p component, of the inspected node: it is then the baseline of its fields
        [[nodiscard]] bool IsOfPrefab(const IComponent& component) const;

        /// Whether the card of @p component shows "Apply to prefab": it is on the inspected node, which the node file has, also when the component is one the file lacks
        [[nodiscard]] bool OffersApply(const IComponent& component) const;

        /// Whether @p component, of the inspected node, has an item that the history's edit journal names and that its row could apply: the card's "Apply to prefab" is enabled then
        [[nodiscard]] bool CanApplyComponent(const IComponent& component) const;

        /// Only notes that the card's "Apply to prefab" of @p component was chosen, which Apply() runs after the cards
        void RequestApplyComponent(const IComponent& component);

        /**
         * @brief Draws the section into the current window; nothing for a node under no instance and for a generated one. Needs a frame in progress
         *
         * The header's item label ends with `##prefab_overrides`, the buttons of the i-th row with `##revert_override<i>` and `##apply_override<i>`, "Revert all" with
         * `##revert_all_overrides`, "Apply all" with `##apply_all_overrides` and "Undo last apply" with `##undo_apply_override`. Under `BeginDisabled` the whole section
         * is disabled.
         */
        void DrawSection();

        /// Whether a click waits for Apply()
        [[nodiscard]] bool HasRequest() const {
            return _requested.has_value() || _allRequested || _applyRequested.has_value() || _applyAllRequested || _undoRequested;
        }

        /// Whether Apply() may remove objects of the tree below the inspected node or make them anew: a revert of more than a field, every apply to a prefab and the undo of one
        [[nodiscard]] bool RequestChangesTree() const;

        /// Does what was clicked since Inspect() of @p node, a node of @p scene: a revert is one step of the scene edit history; an apply to a prefab, and the undo of the last
        /// one, write the node files and are no step, and their result waits for TakeApplyReport()
        void Apply(Scene& scene, SceneNode& node);

        /// What the last Apply() of an apply to a prefab says for a toast; empty when it was none or was taken already
        [[nodiscard]] Optional<PrefabApplyToast> TakeApplyReport();

        /// The toast for @p result: the count and the files, the first two lines left out and how many more, what failed, and the notes of the save
        [[nodiscard]] static PrefabApplyToast DescribeApply(const PrefabApplyResult& result);

        /// The toast for the undo of an apply: the files that went back and the notes, or why it did not
        [[nodiscard]] static PrefabApplyToast DescribeUndo(const PrefabUndoResult& result);

        /// How many applies "Undo last apply" can take back
        [[nodiscard]] size_t GetUndoCount() const {
            return _undos.size();
        }

        /// The saved fields of a component of the inspected node that its list of overrides names; the span is valid until the next call of this or of Inspect()
        Span<const ComponentFieldDifference> Compare(IComponent& component) override;

        /// Only notes the field, which Apply() takes back as the button of its row would. False for one that is not listed or cannot be written
        bool Reset(IComponent& component, StringView field) override;

    private:
        /// What the section shows of one item beside its label
        struct Row {
            String value;  ///< of a field in the prefab, as one line
            String tooltip;
            String applyTooltip;
            bool canApply = false;  ///< nothing is against an apply of the item, whatever the journal says
        };

        /// The item of the field of this serialized name of @p component, of the inspected node
        [[nodiscard]] Optional<size_t> FindFieldItem(const IComponent& component, StringView field) const;
        void ComposeRows();
        void ComposeUndoTooltip();
        void DrawUndoButton();
        void UndoLast(Scene& scene);
        /// Which items the journal names, when the list or the journal moved
        void FollowJournal();

        InstanceOverrides _overrides;
        ContentDocuments& _documents;
        NodeFileSync& _sync;
        Span<const InstanceOverride> _items;  // of the inspected node, good until Apply()
        Vector<Row> _rows;                    // by the place of the item
        Vector<ComponentFieldDifference> _differences;
        Vector<uint8_t> _edited;      // by the place of the item: the journal names its field
        Optional<size_t> _requested;  // the item whose revert was clicked
        Optional<PrefabApplyRequest> _applyRequested;
        Vector<PrefabApplyUndo> _undos;  // the last applies, the newest at the back
        String _undoTooltip;
        Optional<PrefabApplyToast> _report;
        uint64_t _editedList = 0;  // the list version and the journal version `_edited` was made for
        uint64_t _editedJournal = 0;
        uint64_t _node = 0;     // the runtime id of the inspected node
        uint64_t _version = 0;  // of the list `_rows` were made of
        PoolString _ref;        // the node file of the base of the inspected node
        InstancePlaceKind _place = InstancePlaceKind::Outside;
        bool _allRequested = false;
        bool _applyAllRequested = false;
        bool _undoRequested = false;
        bool _canRevertAll = false;
        bool _canApplyAll = false;
    };

}  // namespace BECore
