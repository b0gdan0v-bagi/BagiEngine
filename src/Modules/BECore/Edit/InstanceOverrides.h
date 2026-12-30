#pragma once

#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ContentDocuments;
    class HashSerializer;
    class IComponent;
    class NodeFileDocument;
    class NodeFileImages;
    class NodeFileSync;
    class Scene;

    /// What kind of difference to its node file an InstanceOverride is. `Part` is a UI component of a canvas element
    CORE_ENUM(InstanceOverrideKind, uint8_t, NodeField, ComponentField, ElementField, ElementAdded, ElementRemoved, PartAdded, PartRemoved, ComponentAdded, ComponentRemoved, WholeComponent,
              ChildAdded, ChildRemoved)

    /// How a node stands to the node files (InstanceOverrides): under no instance, in a generated subtree, paired with a node of the prefab of its base, a
    /// child its prefab lacks, below such a child, or under an instance whose node file does not load
    CORE_ENUM(InstancePlaceKind, uint8_t, Outside, Generated, Paired, Added, BelowAdded, Unreadable)

    /// Whether @p kind is the difference of one saved field, which the items of that kind name in `field`
    [[nodiscard]] bool IsFieldKind(InstanceOverrideKind kind);

    /// One difference of an instance to its node file. It names what differs and holds no object of the scene
    class InstanceOverride {
    public:
        InstanceOverrideKind kind = InstanceOverrideKind::NodeField;
        /// SceneNode::GetRuntimeId() of the node that has it; of the parent for an added or a removed child
        uint64_t node = 0;
        /// ChildAdded: the runtime id of that child
        uint64_t child = 0;
        /// The class of the component (static storage) and its place among those of the class on the node; empty for a NodeField and a child
        StringView componentType;
        uint32_t componentOrdinal = 0;
        /// The names that lead from `elements` of a canvas to the element: the one with the field or the part, or the added or removed one
        Vector<PoolString> elements;
        /// The class of the UI component of that element
        StringView part;
        /// The differing field (static storage) of a NodeField, ComponentField or ElementField
        const FieldDesc* field = nullptr;
        /// ChildRemoved: the name of the child in the node file, and its place among the namesakes there
        PoolString name;
        uint32_t ordinal = 0;
        /// The saved text of `field` in the prefab (SaveReflectedField)
        String prefab;
        /// For a person: the node below the asked one, the component, the element and the field, as far as the item has them
        String label;
        /// Why it cannot be reverted; empty when it can
        String refusal;

        [[nodiscard]] bool IsRevertible() const {
            return refusal.empty();
        }

        /// Why an apply to the prefab leaves the item out whatever the journal says; null when it does not. `refusal` less what is refused for a revert only: a removal that
        /// something of its name stands in the way of writes the node file all the same
        [[nodiscard]] const char* ApplyRefusal() const;

        /// Whether both are the same difference of the same thing, whatever the values and the labels say
        [[nodiscard]] bool SameTarget(const InstanceOverride& other) const;

        /// Whether the item belongs to the component of the class @p type at @p ordinal among those of it on the node @p nodeId. A removal of a class that
        /// allows several belongs only to the component the same identity moved to
        [[nodiscard]] bool IsOfComponent(uint64_t nodeId, StringView type, uint32_t ordinal) const;

        /// The key of the item in the edit journal: of its field for a field kind, of its component, its element lists or its child for the others. For a `WholeComponent` the key
        /// of the component only (InstanceOverrides::IsEdited() also asks for that of its element lists)
        [[nodiscard]] EditKey MakeEditKey() const;

    private:
        friend class InstanceOverrides;

        /// Whether the journal keeps the item as removal records: a removed child, or a removed component of a class that allows several
        [[nodiscard]] bool IsRecordedRemoval() const;

        /// A group of one identity or name on a node in which which of the file's each one of the node is cannot be told from their values
        struct Guess {
            EditKey record;      // a removal record of the group
            bool lacks = false;  // a thing of the file has no live one
        };

        // Of a class that allows several (but for ComponentAdded): what names the component in the node file, and its place among those of the class
        // that hold the same
        Optional<PoolString> _identity;
        uint32_t _identityOrdinal = 0;
        uint32_t _removalOrdinal = 0;  // IsRecordedRemoval(): its place among the removal items of its identity or name; edited while the journal holds more records than that
        Optional<uint32_t> _movedTo;   // ComponentRemoved: the ordinal of the added component that holds the same identity
        Vector<Guess> _guessed;        // the groups of the compared nodes that the item is in or below

        // Where a revert acts, good while the list that holds the item is: places in the live lists, objects of the prefab
        UIElementPath _indices;                        // into `elements` of the canvas, down to the element with the field or with the list
        size_t _at = 0;                                // the place in the live list: of what was added, or where what was removed goes back
        const IComponent* _prefabComponent = nullptr;  // ComponentRemoved, WholeComponent
        const SceneNode* _prefabNode = nullptr;        // NodeField, ChildRemoved
        TypedRef _prefabOwner;                         // ElementRemoved, PartRemoved: the object whose list holds it
        size_t _prefabAt = 0;                          // and its place there
    };

    /// How much of what an instance overrides one ApplyToPrefab() takes: one item, the journaled items of one component, or those of a node and everything below it
    CORE_ENUM(PrefabApplyScope, uint8_t, Item, Component, Node)

    /// What to apply to a prefab. Made by the three functions, which say what each scope needs
    class PrefabApplyRequest {
    public:
        /// @p item is one of Of(); like the other scopes it takes the item only when the journal says it was edited
        [[nodiscard]] static PrefabApplyRequest OfItem(const InstanceOverride& item);
        /// The items of @p component, one of @p node, that were edited
        [[nodiscard]] static PrefabApplyRequest OfComponent(const SceneNode& node, const IComponent& component);
        /// The items of @p node and of everything below it that were edited
        [[nodiscard]] static PrefabApplyRequest OfNode(const SceneNode& node);

    private:
        friend class InstanceOverrides;

        PrefabApplyScope _scope = PrefabApplyScope::Item;
        /// Item: the item. Component: the node, the class of the component and its place among those of the class. Node: the node
        InstanceOverride _target;
    };

    /**
     * @brief What it takes to take one ApplyToPrefab() back: the step number of each node file document's history before the first write and after the last,
     * two snapshots of each instance the written files are part of, in every loaded scene (before the write and as the apply left it), and the journal keys the
     * apply forgot
     *
     * Good only while nothing else wrote to those documents, and every instance that was applied from is still in that scene; UndoApplyToPrefab() checks and
     * says. One applied from that was changed since is not taken back; another instance keeps what was done to it since. Single use.
     * The contract: `CLAUDE.md` of this folder, "What an instance overrides".
     */
    class PrefabApplyUndo {
    public:
        PrefabApplyUndo() = default;
        PrefabApplyUndo(PrefabApplyUndo&&) noexcept = default;
        PrefabApplyUndo& operator=(PrefabApplyUndo&&) noexcept = default;
        PrefabApplyUndo(const PrefabApplyUndo&) = delete;
        PrefabApplyUndo& operator=(const PrefabApplyUndo&) = delete;

        /// The runtime id of the root of the scene the apply was made in
        [[nodiscard]] uint64_t GetScene() const {
            return _scene;
        }

        /// Nothing was applied, or the record was used
        [[nodiscard]] bool Empty() const {
            return _files.empty();
        }

        /// The references of the node files the apply wrote
        [[nodiscard]] Vector<String> GetFiles() const;

        /// How many items the apply put into the files
        [[nodiscard]] size_t GetItemCount() const {
            return _items;
        }

    private:
        friend class InstanceOverrides;

        struct File {
            PoolString ref;
            size_t before = 0;  // CommandHistory::GetStepNumber() of the document ahead of the first write
            size_t after = 0;   // and behind the last
            String text;        // the bytes of the file ahead of it: a save keeps what it can of the layout, a jump back would not
        };
        struct Instance {
            uint64_t id = 0;
            NodeSnapshot snapshot;  // as authored, taken before the write
            NodeSnapshot left;      // as authored, once the apply was done: tells whether it was changed since
            uint64_t scene = 0;     // of one the apply was not made from: the runtime id of the root of its scene
        };

        uint64_t _scene = 0;  // the runtime id of the root of the scene the apply was made in
        size_t _items = 0;
        Vector<File> _files;
        Vector<Instance> _instances;  // applied from
        Vector<Instance> _others;     // the rest: what one of them held by itself and the apply put into the file does not come back by following the file
        Vector<EditKey> _forgotten;
    };

    /// What ApplyToPrefab() did. A line of `skipped` is one item that was left out, with the reason
    struct PrefabApplyResult {
        /// The items now in a node file
        size_t applied = 0;
        /// The references of the node files that were written
        Vector<String> files;
        Vector<String> skipped;
        /// What a save had to say beside the write (unsaved edits of the document that went into the file, what the writer could not keep as it was) and
        /// the instances that kept their values instead of following the files, with the reason
        Vector<String> notes;
        /// Why nothing was done for some or all files: not editable, would not load, not saved, a Play runs. Empty when none failed
        String error;
        /// The instances of the scenes that were made anew from the changed files
        size_t replaced = 0;
        /// How to take it back; empty when nothing was applied
        PrefabApplyUndo undo;
    };

    /// What UndoApplyToPrefab() did
    struct PrefabUndoResult {
        /// The references of the node files that went back
        Vector<String> files;
        /// What a save said, and an instance that could not be put back
        Vector<String> notes;
        /// Why nothing was done (or, for a failed save, what could not be taken back). Empty on success
        String error;
        /// The instances made anew from the old files, and those put back from their snapshots
        size_t replaced = 0;
        size_t restored = 0;
        /// The refusal is of something a step of the scene history may bring back: the record is worth keeping
        bool retryable = false;
    };

    /**
     * @brief What a node of a scene and everything below it overrides of the node files, item by item. Main thread only
     *
     * Holds the prefabs it compared with, objects of the types of a game: it is a member of its user, who dies ahead of the game. The contract: `CLAUDE.md`
     * of this folder, "What an instance overrides".
     */
    class InstanceOverrides {
    public:
        /// @p images are those the instances were made from; they outlive this
        explicit InstanceOverrides(NodeFileImages& images);
        ~InstanceOverrides();
        InstanceOverrides(const InstanceOverrides&) = delete;
        InstanceOverrides& operator=(const InstanceOverrides&) = delete;

        /// The instance whose node file @p node is read against: the outermost one at or above it, below an added child the outermost one from there.
        /// Null for a node under no instance and for a generated one
        [[nodiscard]] SceneNode* FindBase(SceneNode& node);

        /// How @p node stands to the node files
        [[nodiscard]] InstancePlaceKind PlaceOf(SceneNode& node);

        /**
         * @brief The overrides of @p node and of everything below it, as a save of the authored values would write them
         *
         * Valid until the next call. Asking again about the same node allocates nothing while neither it, what a draw wrote into it nor an image changed.
         */
        [[nodiscard]] Span<const InstanceOverride> Of(SceneNode& node);

        /// Moves each time Of() makes its list anew, for a reader that keeps what it made of the items
        [[nodiscard]] uint64_t GetListVersion() const {
            return _listVersion;
        }

        /**
         * @brief Takes @p item, of a node of @p scene, back to what the node file has, as one step of the scene edit history
         *
         * False, with nothing recorded, for an item that is not revertible or that the node no longer has. @p item may be one of the span of Of(),
         * which is over afterwards.
         */
        bool Revert(Scene& scene, const InstanceOverride& item);

        /// Reverts, as one step, every revertible item of @p node and below; the name of @p node itself stays. False when nothing was recorded
        bool RevertAll(Scene& scene, SceneNode& node);

        /**
         * @brief Writes the live values of the items of @p request into the node files of the instances they belong to, and makes every instance of them follow
         *
         * Per file the structural items are spliced in one at a time, then one write for each node and component of the fields; one save and, once the files are saved, one
         * NodeFileSync::Apply(); each instance keeps the overrides it has besides, and the applied item is none after it. Every scope takes only what @p journal says was edited; the rest is a line of
         * `skipped`. @p documents give the open documents of the node files, so unsaved edits of a node file window go into the save. Nothing is recorded in the scene's history. The contract:
         * `CLAUDE.md` of this folder, "What an instance overrides".
         */
        [[nodiscard]] PrefabApplyResult ApplyToPrefab(Scene& scene, const PrefabApplyRequest& request, EditJournal& journal, ContentDocuments& documents, NodeFileSync& sync);

        /**
         * @brief Takes the apply that made @p record back: the node files return to what they held before it, every instance to what it was, with the overrides the
         * apply dropped, and the journal gets the keys back, so the apply can be done again
         *
         * An instance applied from that was changed since the apply keeps what it is now, with a note; another one gets back what the apply took from it, under
         * what was done to it since; one that was moved stays where it is. Refused, with nothing changed,
         * when a Play runs, @p scene is another one, an instance of the record is gone from it, or the history of a document is not where the apply left it
         * (someone wrote to the file, in a window or on the disk). The scene's steps are dropped, as a node file swap drops them, no step is recorded, and the
         * scene counts as changed. @p record is used up on success.
         */
        static PrefabUndoResult UndoApplyToPrefab(Scene& scene, PrefabApplyUndo& record, EditJournal& journal, ContentDocuments& documents, NodeFileSync& sync);

        /// Whether @p journal says @p item was edited: what ApplyToPrefab() takes. Of every kind
        [[nodiscard]] static bool IsEdited(const InstanceOverride& item, const EditJournal& journal);

    private:
        class Comparison;
        class PrefabApplication;

        struct Place {
            InstancePlaceKind kind = InstancePlaceKind::Outside;
            SceneNode* base = nullptr;
            const SceneNode* prefab = nullptr;  // Paired: the node of the prefab of `base` that stands for the node
        };

        /// Makes the change that reverts @p item, one of the list as it is now, through the scene edit history; false when it did not happen
        [[nodiscard]] bool Apply(Scene& scene, const InstanceOverride& item);
        /// The open document of the node file @p ref, read afresh; null, with the reason in @p why, for a file that cannot be edited
        [[nodiscard]] static NodeFileDocument* OpenNodeFile(ContentDocuments& documents, PoolString ref, String& why);
        /// Lets go of the prefabs when an image changed
        void FollowImages();
        [[nodiscard]] Place Locate(SceneNode& node);
        /// The place of @p node, an instance that is the base of its own subtree
        [[nodiscard]] Place PlaceOfBase(SceneNode& node);
        /// The node file @p ref expanded without overrides; null when it does not load or a limit cuts it
        [[nodiscard]] const SceneNode* Prefab(PoolString ref);
        /// Moves with everything the list of @p node is made of
        [[nodiscard]] uint64_t Sign(SceneNode& node, const Place& place);
        void SignTree(SceneNode& node, HashSerializer& hash);

        NodeFileImages& _images;
        uint64_t _imagesVersion = 0;
        uint64_t _listVersion = 0;
        HashMap<PoolString, IntrusivePtr<SceneNode>> _prefabs;
        ReflectedFieldLayouts _fields;
        ReflectedFieldLayouts _nodeFields;
        Vector<InstanceOverride> _items;
        Optional<uint64_t> _signature;  // of what `_items` was made of
    };

}  // namespace BECore
