#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// What an EditKey is the key of
    CORE_ENUM(EditKeyKind, uint8_t, Field, Component, ElementList, ChildAdded, ChildRemoved, ComponentRemoved)

    /**
     * @brief What a person or a control client edited through the history of a scene, named as the items of `InstanceOverrides` name it
     *
     * - `Field`: a node, a component by its class and its place among those of the class, the names of the canvas elements down to the one with the field,
     *   the UI component of that element and the serialized field. A node's own field (`layer`) has no component. The names are those the elements had at
     *   the edit: a later rename makes another element of it to a node file, so the keys of the old name are never asked for again.
     * - `Component`: a component added, removed or replaced on a node, by its class and its place among those of the class.
     * - `ComponentRemoved`: the removal of a component of a class that allows several (IComponent::AllowsSeveral()), by its identity (SeveralIdentityOf())
     *   in `name`, so it names the one the node file holds whatever leaves or joins beside it.
     *   A change of the identity and a move are removals too: the node file then holds what the node no longer has at that place.
     * - `ElementList`: an element or a UI component of an element added or removed in a canvas component. By the component, not by element name: an element is
     *   renamed after it is added, and a key by name would miss it.
     * - `ChildAdded`: the node is the parent, `child` the runtime id of the new child. `ChildRemoved`: the node is the parent, `name` the name of what went.
     *
     * `ComponentRemoved` and `ChildRemoved` are removal records, one for each removal. Those of one identity or name on a node are interchangeable:
     * `componentOrdinal` only keeps them apart, and what counts is how many there are (EditJournal::CountRemovals()).
     */
    struct EditKey {
        /// `SceneNode::GetRuntimeId()`; of the parent for a child kind
        uint64_t node = 0;
        /// The class of the component (static storage); empty for a field of the node and for a child kind
        StringView componentType;
        uint32_t componentOrdinal = 0;
        SmallVector<PoolString, 4> elements;
        /// The class of the UI component of that element; empty for a field of the element itself
        StringView part;
        /// The serialized name of the field (static storage)
        StringView field;
        EditKeyKind kind = EditKeyKind::Field;
        /// ChildAdded: the runtime id of the child
        uint64_t child = 0;
        /// ChildRemoved: the name of the child. ComponentRemoved: the identity of the component
        PoolString name;

        [[nodiscard]] static EditKey OfComponent(uint64_t node, StringView type, uint32_t ordinal = 0);
        [[nodiscard]] static EditKey OfElementList(uint64_t node, StringView type, uint32_t ordinal);
        [[nodiscard]] static EditKey OfChildAdded(uint64_t parent, uint64_t child);
        [[nodiscard]] static EditKey OfChildRemoved(uint64_t parent, PoolString name, uint32_t ordinal = 0);
        [[nodiscard]] static EditKey OfComponentRemoved(uint64_t node, StringView type, PoolString identity, uint32_t ordinal);

        [[nodiscard]] bool operator==(const EditKey& other) const;
    };

    struct EditKeyHash {
        [[nodiscard]] size_t operator()(const EditKey& key) const;
    };

    /**
     * @brief What a person or a control client edited through the history of the scene
     *
     * A write that is no step (a draw, the code of a component in `Update`, a Play) is never in it: that tells an edit from a value the game wrote, which a
     * save of the scene would carry all the same. `SceneEditHistory` records into it where an edit becomes a command; it is no scan of the steps, which go at
     * their cap and at a node file swap. The keys a step added travel in the step (EditJournalCommand), so its undo takes them out and its redo puts them
     * back. It is cleared when the history is bound to another scene, and not by a node file swap, which keeps the runtime ids of the nodes it pairs. Main
     * thread only.
     */
    class EditJournal {
    public:
        /// False when the key was there already
        bool Add(EditKey key) {
            const bool added = _keys.insert(eastl::move(key)).second;
            _version += added ? 1u : 0u;
            return added;
        }

        [[nodiscard]] bool Has(const EditKey& key) const {
            return _keys.find(key) != _keys.end();
        }

        /// False when the key was not there
        bool Forget(const EditKey& key) {
            const bool erased = _keys.erase(key) != 0;
            _version += erased ? 1u : 0u;
            return erased;
        }

        /// The removal records of the kind, node, class and identity or name of @p record, whatever their ordinals: an undo and redo after a revert can leave a gap
        [[nodiscard]] uint32_t CountRemovals(const EditKey& record) const;

        /**
         * @brief Takes back one edit of @p key and answers the key that left
         *
         * A removal record stands for the place `componentOrdinal` among the removals of its identity or name: while there are more records than that, one of them leaves,
         * the last, so that the places of the others stay. Any other key leaves as Forget() takes it.
         */
        Optional<EditKey> ForgetRecord(const EditKey& key);

        void Clear() {
            ++_version;
            _keys.clear();
        }

        /**
         * @brief Gives the keys of the components of @p type on @p node the ordinals @p renumber answers for theirs, and drops those it answers none for
         *
         * Removal records stay: their ordinals count what is gone too. The keys that left the set go to @p taken, those new in it to @p added.
         */
        void Renumber(uint64_t node, StringView type, FunctionRef<Optional<uint32_t>(uint32_t)> renumber, Vector<EditKey>& taken, Vector<EditKey>& added);

        /// The ordinal of the next removal record of a component of @p type and @p identity on @p node, past those held here and those of @p pending, which are yet
        /// to be added: two of one identity that leave in one step are two records
        [[nodiscard]] uint32_t RemovalOrdinal(uint64_t node, StringView type, PoolString identity, const Vector<EditKey>& pending) const;

        /// The record of the next removal of a child of @p name from @p parent, past those held here
        [[nodiscard]] EditKey NextChildRemoval(uint64_t parent, PoolString name) const;

        /// Moves whenever the set changes, for a reader that keeps what it made of Has()
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

        [[nodiscard]] size_t Count() const {
            return _keys.size();
        }

    private:
        /// @p record with the first ordinal that neither this nor @p pending holds
        [[nodiscard]] EditKey FirstFree(EditKey record, const Vector<EditKey>& pending) const;

        HashSet<EditKey, EditKeyHash> _keys;
        uint64_t _version = 0;
    };

    /**
     * @brief The keys one step put into the edit journal or took out of it, kept in the step so that undo and redo follow
     *
     * `added` are the keys that were new to the journal when the step was made: an undo forgets them, a redo adds them again, so a key an earlier step put
     * there stays when a later one is undone. `forgotten` are the keys a revert took out: a redo forgets them again, and an undo does not bring them back
     * (the value it restores may be one the code wrote). `taken` are the keys a new numbering of components left no place for: an undo adds them again.
     * It changes no scene, so it never counts as an edit: `HasNoChange()` is true.
     */
    class EditJournalCommand : public IEditCommand {
    public:
        EditJournalCommand(Vector<EditKey> added, Vector<EditKey> forgotten, Vector<EditKey> taken = {}) : _added(eastl::move(added)), _forgotten(eastl::move(forgotten)), _taken(eastl::move(taken)) {}

        /// Joins the keys of a newer one of the same step; never a new numbering, whose keys hold only in its place among the commands
        [[nodiscard]] bool Absorb(IEditCommand& newer) override;

        [[nodiscard]] bool HasNoChange() const override {
            return true;
        }

        void Apply(EditJournal& journal, EditSide side) const;

    private:
        Vector<EditKey> _added;
        Vector<EditKey> _forgotten;
        Vector<EditKey> _taken;
    };

}  // namespace BECore
