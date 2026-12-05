#pragma once

#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class HashSerializer;
    class IComponent;
    class NodeFileImages;
    class Scene;

    /// What kind of difference to its node file an InstanceOverride is. `Part` is a UI component of a canvas element
    CORE_ENUM(InstanceOverrideKind, uint8_t, NodeField, ComponentField, ElementField, ElementAdded, ElementRemoved, PartAdded, PartRemoved, ComponentAdded, ComponentRemoved, WholeComponent,
              ChildAdded, ChildRemoved)

    /// How a node stands to the node files (InstanceOverrides): under no instance, in a generated subtree, paired with a node of the prefab of its base, a
    /// child its prefab lacks, below such a child, or under an instance whose node file does not load
    CORE_ENUM(InstancePlaceKind, uint8_t, Outside, Generated, Paired, Added, BelowAdded, Unreadable)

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

        /// Whether both are the same difference of the same thing, whatever the values and the labels say
        [[nodiscard]] bool SameTarget(const InstanceOverride& other) const;

    private:
        friend class InstanceOverrides;

        // Where a revert acts, good while the list that holds the item is: places in the live lists, objects of the prefab
        UIElementPath _indices;                        // into `elements` of the canvas, down to the element with the field or with the list
        size_t _at = 0;                                // the place in the live list: of what was added, or where what was removed goes back
        const IComponent* _prefabComponent = nullptr;  // ComponentRemoved, WholeComponent
        const SceneNode* _prefabNode = nullptr;        // NodeField, ChildRemoved
        TypedRef _prefabOwner;                         // ElementRemoved, PartRemoved: the object whose list holds it
        size_t _prefabAt = 0;                          // and its place there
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

    private:
        class Comparison;

        struct Place {
            InstancePlaceKind kind = InstancePlaceKind::Outside;
            SceneNode* base = nullptr;
            const SceneNode* prefab = nullptr;  // Paired: the node of the prefab of `base` that stands for the node
        };

        /// Makes the change that reverts @p item, one of the list as it is now, through the scene edit history; false when it did not happen
        [[nodiscard]] bool Apply(Scene& scene, const InstanceOverride& item);
        /// Lets go of the prefabs when an image changed
        void FollowImages();
        [[nodiscard]] Place Locate(SceneNode& node);
        /// The place of @p node, an instance that is the base of its own subtree
        [[nodiscard]] Place PlaceOfBase(SceneNode& node);
        /// The node file @p ref expanded without overrides; null when it does not load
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
