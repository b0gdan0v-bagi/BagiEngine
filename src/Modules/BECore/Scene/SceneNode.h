#pragma once

#include <BECore/Memory/Pooled.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/NodeId.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class NodeSnapshot;
    class RectComponent;
    class Scene;
    class SceneIdIndex;
    class TransformComponent;
    class WorldStreamingComponent;

    /// Editor-only state of a node (a bit set, so a plain enum with operators, not CORE_ENUM): never serialized, never saved, never copied by Scene::DuplicateNode
    enum class EditorFlags : uint8_t {
        None = 0,
        Hidden = 1,  ///< the node and its descendants draw nothing; they keep their draw rank and still update
        Locked = 2,  ///< the editor refuses to rename, delete, move or edit the node
    };

    constexpr EditorFlags operator|(EditorFlags a, EditorFlags b) {
        return static_cast<EditorFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
    }

    constexpr EditorFlags operator&(EditorFlags a, EditorFlags b) {
        return static_cast<EditorFlags>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
    }

    constexpr EditorFlags operator~(EditorFlags a) {
        return static_cast<EditorFlags>(~static_cast<uint8_t>(a));
    }

    class SceneNode : public RefCounted {
        BE_CLASS(SceneNode, FACTORY_BASE, ELEMENT = node, REGISTER_SELF)
    public:
        BE_POOLED_SINGLE_THREAD(SceneNode)

        /// Components a node keeps without a heap block: a transform, a rect and a renderer cover nearly every node a scene or a spawner builds
        static constexpr size_t kInlineComponents = 3;
        /// Children a node keeps without a heap block: nearly every node is a leaf and pays 8 B per slot, so one is all the inline list affords
        static constexpr size_t kInlineChildren = 1;
        /// The longest name an edit gives a node, in bytes (the Scene Editor's rename field, the control API); a file may hold a longer one
        static constexpr size_t kMaxNameBytes = 255;

        using ComponentList = SmallVector<IntrusivePtr<IComponent>, kInlineComponents>;
        using ChildList = SmallVector<IntrusivePtr<SceneNode>, kInlineChildren>;

        /// Detaches the components and the children that still name this node: both may outlive it in somebody's hands
        ~SceneNode() override;

        /**
         * @brief The number of this node at run time: from 1, unique in the process and never given to another node
         *
         * Names a node where a pointer cannot, since the pool gives a dead node's address to a new one. No file and no copy keeps it: a duplicated or
         * a reloaded node has a new one. An undo of a removal makes the node anew and gives it the old number back (RestoreRuntimeId).
         */
        [[nodiscard]] uint64_t GetRuntimeId() const {
            return _runtimeId;
        }

        /// GetRuntimeId() as a field of an event holds it
        [[nodiscard]] NodeId GetNodeId() const {
            return {_runtimeId};
        }

        SceneNode* GetParent() const;

        /// How many nodes are above this one: 0 for a node without a parent
        [[nodiscard]] size_t GetDepth() const;

        /// The scene whose tree holds this node: null for a node of no scene, once the scene died, and in a subtree RemoveChild() took out, whose scene may be gone
        [[nodiscard]] Scene* TryGetScene() const;

        /// True for a node Scene::RemoveNodeLater() was asked to take out and for everything below it, before it is gone and after
        [[nodiscard]] bool IsPendingRemoval() const;

        /// True when @p ancestor is above this node (its parent, the parent's parent, ...); a node is not its own ancestor
        bool IsDescendantOf(const SceneNode& ancestor) const;
        const ChildList& GetChildren() const;

        /**
         * @brief A number that changes with every write of the child list and of the name of a child; no two writes in the process give the same one
         *
         * While a parent answers the number it did, its children are the same nodes under the same names, so a borrowed pointer to one is still good.
         */
        [[nodiscard]] uint64_t GetChildrenRevision() const {
            return _childrenRevision;
        }

        /**
         * @brief Makes a child node at run time, appended to the children of this node
         *
         * The child is generated (IsGenerated()): the scene editor's Save leaves it out, because the component that made it makes it again at the next
         * start. A caller that stands for the editor (the "Add node" of the scene editor) clears the flag of what it makes.
         */
        IntrusivePtr<SceneNode> AddChild(PoolString name);
        /**
         * @brief Takes @p child out of this node with everything below it; nothing happens for null or a node that is no child of this one
         *
         * The components of the subtree are told OnDetached() first, while it still stands in the tree, and the scene refuses inserts and moves
         * meanwhile. A hook may take the child out itself: the call then does nothing more. The node dies with its last holder, so a caller that
         * uses it afterwards holds an IntrusivePtr
         */
        void RemoveChild(SceneNode* child);

        /// Makes GetParent() answer below this node in a tree that was read and never wired, attaching nothing; nothing happens to a node of a scene
        void LinkParents();

        /// Gives a node that is in no scene yet the number of the removed node it stands for
        void RestoreRuntimeId(uint64_t id, PassKey<NodeSnapshot>);

        /// Attaches @p component after the others, in place of the one of its type when the type does not allow several (IComponent::AllowsSeveral())
        void AddComponent(IntrusivePtr<IComponent> component);
        /**
         * @brief Puts a component that is initialized already (DeserializeComponent) at @p index among the components, clamped to their number
         *
         * Attached as AddComponent() attaches one, but without a second Initialize(), and it replaces nothing: false, with nothing changed, for an empty
         * pointer, a component that has a node and a second of a type that allows one.
         */
        bool InsertComponent(IntrusivePtr<IComponent> component, size_t index);
        /**
         * @brief Appends a component to a node that was never in a scene, as a load holds one there: Scene::InsertNode() attaches it
         *
         * The caller has initialized it. False, with nothing changed, for an empty pointer, a component that has a node, a second of a type that allows one and a
         * node that is in a scene or has a parent.
         */
        bool AppendLoadedComponent(IntrusivePtr<IComponent> component);
        /// Takes the children of a node that was never in a scene, for a caller that puts them back with Scene::InsertNode() one at a time. None from a node of a scene
        [[nodiscard]] ChildList TakeLoadedChildren();
        /// Takes the first component of this type out and detaches it (IComponent::TryGetNode() is null afterwards)
        void RemoveComponent(PoolString typeName);
        /// Takes this component out, when the node holds it
        void RemoveComponent(IComponent& component);
        /// Gives @p component the place @p index among the components, clamped to the last; nothing is detached. False for one this node does not hold
        bool MoveComponent(IComponent& component, size_t index);
        IntrusivePtr<IComponent> GetComponent(StringView typeName) const;

        template <typename T>
        IntrusivePtr<T> GetComponent() const {
            auto base = GetComponent(T::GetStaticTypeName());
            if (!base) {
                return {};
            }
            return IntrusivePtr<T>(static_cast<T*>(base.Get()));
        }

        /**
         * @brief The TransformComponent and the RectComponent of the node (that exact class, as GetComponent<T>()), null without one
         *
         * Not owned: valid while the node holds the component. A node that has a scene answers without a lookup, from what its own changes of
         * the components keep current before any component code runs; a node without a scene searches its list, which a load writes directly.
         * So nothing may deserialize into a node that is in a scene.
         */
        [[nodiscard]] TransformComponent* FindTransform() const;
        [[nodiscard]] RectComponent* FindRect() const;

        PoolString GetName() const;
        void SetName(PoolString name);

        /**
         * @brief Draw layer of this node: a lower layer is drawn first (further back).
         *
         * The layer belongs to the node alone, its children do not inherit it. See Scene::Draw().
         */
        int32_t GetLayer() const;
        void SetLayer(int32_t layer);

        /**
         * @brief The place of this node among the direct children of a draw group (IsDrawGroup()): in the block of the group a lower key is drawn
         * first. Under any other node it does nothing
         *
         * A run-time value: no file, no Serialize and no copy keeps it. See Scene::Draw().
         */
        [[nodiscard]] int32_t GetDrawKey() const;
        void SetDrawKey(int32_t key);

        /**
         * @brief The flag a script or a component writes: while false, this node and its subtree are not drawn, take no pointer input and are not
         * picked. They keep their draw rank and still update
         *
         * A run-time value like the draw key, and apart from EditorFlags::Hidden. It alone does not say whether the node is drawn: IsDrawn() does.
         */
        [[nodiscard]] bool IsVisible() const;
        void SetVisible(bool visible);

        /// Visible and not withheld: what a draw, a pick and a test of being shown ask of each node on the way up
        [[nodiscard]] bool IsDrawn() const;
        /// Keeps the node and its subtree from being drawn whatever SetVisible() is given, for a streamed piece that is not whole. Never saved or copied
        void SetWithheld(bool withheld, PassKey<WorldStreamingComponent>);

        /// True when this node and every node above it IsDrawn()
        [[nodiscard]] bool IsVisibleInTree() const;

        /// True when a component of this node makes its subtree one block of the draw order (IComponent::IsDrawGroup())
        [[nodiscard]] bool IsDrawGroup() const;

        /**
         * @brief The node file this node was expanded from (`nodes/MahjongHud`), empty for a node written inline
         *
         * Set by the scene loader for every `<node ref>`, at any depth, and by Scene::InstantiateNode; a copy of a node
         * (Scene::DuplicateNode, an undo) keeps it. A save reads it and writes the node back as a reference with its
         * overrides, or as patches of the instance around it when that one's node file nests it. Nothing else writes it,
         * and a hand-written `sourceRef` in a scene file is not supported.
         */
        PoolString GetSourceRef() const;
        void SetSourceRef(PoolString sourceRef);

        /**
         * @brief The id of this node in the text that wrote its element, which references name it by (Scene/CLAUDE.md, "Object references")
         *
         * Saved, left out of a file when empty. Non-empty ids hold no `/`. Written through the setter only once the node is in a scene: a write past it
         * is not seen by the references of the scene.
         */
        [[nodiscard]] PoolString GetRefId() const {
            return _refId;
        }
        void SetRefId(PoolString id);

        /// The same for an instance only: its id in the text that wrote its `<node ref>`, which is how what stands outside names it
        [[nodiscard]] PoolString GetInstanceId() const {
            return _instanceId;
        }
        void SetInstanceId(PoolString id);

        /**
         * @brief Editor-only flags of this node (hidden, locked)
         *
         * A plain member, not a reflected field: no file, no Serialize and no copy sees it, and the scene editor resets it when it
         * goes away (Scene::ClearEditorFlags()). SceneDrawSystem skips drawing a node that is hidden or has a hidden ancestor.
         */
        EditorFlags GetEditorFlags() const;
        void SetEditorFlags(EditorFlags flags);
        bool HasEditorFlag(EditorFlags flag) const;

        /**
         * @brief True for a node made at run time (AddChild, Scene::CreateNode, Scene::InstantiateNode), false for one read from a file or made by Scene::DuplicateNode
         *
         * A generated node and its subtree are not saved (Scene::PrepareForSave) and not copied by Scene::DuplicateNode: the code that made it makes it again, so a
         * saved copy would double it. SetGenerated(false) turns a node into authored content, which is what the editor does with the nodes it adds.
         * A plain member, not a reflected field: no file, no Serialize and no copy sees it.
         */
        bool IsGenerated() const;
        void SetGenerated(bool generated);

        /// True when this node or one above it, the root aside, is generated: a save writes neither it nor what is done to it
        bool IsGeneratedInTree() const;

        /**
         * @brief True for a node a script spawned or cloned, and for what was below it then: it counts against the spawned nodes its scene may hold
         *
         * A plain member like IsGenerated(): no file and no copy sees it, a state dump keeps it.
         */
        bool IsSpawned() const;
        void SetSpawned(bool spawned);

        const ComponentList& GetComponents() const;

    private:
        friend class Scene;
        friend class SceneIdIndex;
        friend class IComponent;
        friend class TransformComponent;

        /// Tells the transforms and the rects below their nodes, and the children their parents, so that the first OnAttached() finds every box where it is
        void LinkSubtree();
        /// Attaches the components of this node and of those below it, in tree order; after LinkSubtree() of the whole subtree
        void AttachSubtree(Scene* scene, SceneNode* parent);

        /// IComponent::OnAttached() of @p component, which may be told OnDetached() again from here on
        static void NotifyAttached(IComponent& component);
        /// IComponent::OnDetached() of @p component, once, when it is attached here: one not wired yet, or attached to another node since, is not told
        void NotifyDetached(IComponent& component) const;
        /// NotifyDetached() of every component of this node and of those below it, in tree order
        void NotifyDetachedSubtree();

        /// True in a subtree RemoveChild() took out: its nodes still name their scene, which may be gone by now
        [[nodiscard]] bool IsTakenOut() const;

        /// The scene whose id index and lists may hold this node: a node that is joining is indexed before it has a scene of its own
        [[nodiscard]] Scene* IndexingScene() const;

        /// The cached places (TransformComponent) of this node and of those below it are stale
        void InvalidateWorlds();
        void InvalidateWorldsBelow();
        /// After @p component joined the node: a transform is a new parent for those below, a rect moves the box
        void InvalidateWorldsFor(const IComponent& component);

        /// The component of exactly this class in the list, or null
        [[nodiscard]] IComponent* SearchComponent(StringView typeName) const;
        template <typename T>
        [[nodiscard]] T* SearchComponent() const {
            return static_cast<T*>(SearchComponent(T::GetStaticTypeName()));
        }

        /// Puts the update entries of the components that allow several into their order on the node: after one of them joined or moved
        void OrderUpdaters();

        /// The place of @p component in the list, or its end
        [[nodiscard]] ComponentList::iterator FindPlace(const IComponent& component);

        /// Reads _transform and _rect from the list again: after every change of it that the node makes itself
        void RefreshGeometry();

        /// Clears the node of @p component unless it was attached to another node since it joined this one
        void Detach(IComponent& component) const;

        /// The next id of GetRuntimeId(); any thread may make a node
        [[nodiscard]] static uint64_t NextRuntimeId();

        /// Takes a new GetChildrenRevision(): after every write of _children and of the _name of one of them
        void MarkChildrenChanged();

        // The members that are not reflected sit where the alignment of their neighbours would leave padding: nodes are many
        EditorFlags _editorFlags = EditorFlags::None;
        bool _generated = false;
        bool _spawned = false;
        bool _takenOut = false;  // set on the node RemoveChild() took out, for good: no scene takes it back
        bool _visible = true;
        bool _withheld = false;
        bool _indexedById = false;     // the id index of a scene has pointed here
        bool _pendingRemoval = false;  // set by Scene::RemoveNodeLater() on the node it was asked for, for good
        BE_REFLECT_FIELD PoolString _name;
        BE_REFLECT_FIELD int32_t _layer = 0;
        int32_t _drawRank = 0;  // index of the node in SceneDrawList::items, written by Scene::DrawRanksWritten(); read through Scene::GetDrawRank() only
        int32_t _drawKey = 0;
        BE_REFLECT_FIELD PoolString _sourceRef;
        BE_REFLECT_FIELD PoolString _refId;
        BE_REFLECT_FIELD PoolString _instanceId;
        Scene* _scene = nullptr;
        SceneNode* _parent = nullptr;
        TransformComponent* _transform = nullptr;  // FindTransform() and FindRect(); read only while the node has a scene
        RectComponent* _rect = nullptr;
        uint64_t _runtimeId = NextRuntimeId();
        uint64_t _childrenRevision = 0;  // 0 until the first write: a list that was loaded has had none
        BE_REFLECT_FIELD BE_FIELD_ATTRS(no_factory) ComponentList _components;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(no_factory) ChildList _children;
    };

    /// The node with the id @p id (SceneNode::GetRuntimeId()) among @p root and its descendants, or null. A walk of the tree that allocates nothing
    [[nodiscard]] SceneNode* FindNodeByRuntimeId(SceneNode& root, uint64_t id);

    /// Appends to @p out the runtime ids of @p root and its descendants, each before its children
    void CollectRuntimeIds(const SceneNode& root, Vector<uint64_t>& out);

    /// How many nodes @p root and its descendants are
    [[nodiscard]] size_t CountSubtreeNodes(const SceneNode& root);

}  // namespace BECore
