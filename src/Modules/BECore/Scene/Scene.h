#pragma once

#include <BECore/Config/XmlNode.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Scene/SceneDrawList.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Scene/SceneUpdateList.h>
#include <BECore/Scene/SceneView.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace BECore {

    class SceneManager;
    class SceneDrawSystem;
    class IComponent;
    class OriginShiftComponent;
    class TransformComponent;

    class Scene : public RefCounted {
        BE_CLASS(Scene, FACTORY_BASE)
    public:
        /// Tells every component of the tree OnDetached(), with inserts and moves refused as at a removal, destroys the systems, then the nodes forget the
        /// scene: one that somebody still holds outlives it
        ~Scene() override;

        void Initialize();

        /**
         * @brief While one lives, an insert leaves the check of the new references to the end of the last one, for a caller that puts nodes in one at a
         * time which may name each other
         */
        class ReferenceCheckHold {
        public:
            explicit ReferenceCheckHold(Scene& scene);
            ReferenceCheckHold(ReferenceCheckHold&& other) noexcept;
            ReferenceCheckHold& operator=(ReferenceCheckHold&&) = delete;
            ~ReferenceCheckHold();

        private:
            Scene* _scene;
        };

        /**
         * @brief Update the scene: first every fixed step due this frame (the fixed update list, then the simulation list), then the frame list.
         *
         * Each pass runs an update list of the scene (components that registered with SubscribeInScene of SceneFixedUpdateEvent,
         * SceneSimulationEvent or SceneUpdateEvent; see IComponent::OnAttached()) and then emits the event for the plain subscribers, which are not
         * scene bound. The simulation pass of a step starts after the whole fixed pass, so a component a fixed handler adds runs in it. The
         * lists run only while the scene is active, read once at the start: an inactive scene updates no component, and a handler that
         * switches the active scene does not cut the pass. Last registered runs first; a component a handler adds first runs in the next pass,
         * one a handler removes (node or component) or disables and that has not run yet does not run.
         *
         * The nodes of RemoveNodeLater() leave at its start and after each pass; a nested call removes none.
         *
         * Reads the frame from CoreManager::GetTime(), so call it once per frame, after Time advanced. First it sends
         * SceneEvents::SceneViewChangedEvent when the active view changed since the last send (decided in Draw(), announced here).
         * Then, while the scene is active, the origin moves when an OriginShiftComponent asks (`Scene/Origin/CLAUDE.md`).
         */
        void Update();

        /// The place where the scene positions are counted from; zero until an origin shift. A scene file does not keep it
        [[nodiscard]] const Vec3d& GetOrigin() const {
            return _origin;
        }

        /// For what brings a kept state back, before it makes the nodes: nothing moves and nobody is told, unlike a shift
        void RestoreOrigin(const Vec3d& origin) {
            _origin = origin;
        }

        /// The scene position of @p place, rounded to float: exact enough near the origin only
        [[nodiscard]] Vec3 ToScene(const Vec3d& place) const {
            return (place - _origin).ToFloat();
        }

        /// The place of the scene position @p position: what an origin shift does not move
        [[nodiscard]] Vec3d ToPlace(const Vec3& position) const {
            return Vec3d(position) + _origin;
        }

        /// Whether an OriginShiftComponent is in the tree, so the origin may move: for what keeps something only to answer a shift
        [[nodiscard]] bool AsksForOriginShift() const {
            return !_originFocuses.empty();
        }

        /// Called by OriginShiftComponent only, as it joins and leaves the tree of the scene
        void AddOriginFocus(const OriginShiftComponent& component, PassKey<OriginShiftComponent>);
        void RemoveOriginFocus(const OriginShiftComponent& component, PassKey<OriginShiftComponent>);

        /**
         * @brief Draw every component in draw order: by SceneNode::GetLayer(), then scene order (depth-first, a parent before its children).
         *
         * A draw group (SceneNode::IsDrawGroup()) draws its subtree as one block at its own place in that order, so nothing from outside comes
         * between. In the block the group node comes first, then the nodes below by their layer (counted within the block: a negative one is a
         * pass under all of its layer 0), then SceneNode::GetDrawKey() of the group's child that is or holds the node, then scene order. A group
         * in a group is a block in the block.
         *
         * SceneDrawSystem walks the draw list (SceneDrawList): it draws QuadRendererComponent and SpriteRendererComponent itself (the first of
         * each per node) and calls IComponent::OnDraw() of every other component that has one, leaving the disabled ones out; no event handler order is involved. The list is
         * rebuilt only when a node, a component, a layer, a draw key, a visibility or the editor flags changed since the last build; a field of a
         * component is read at draw time, so a change of it shows in the next draw.
         * Nothing may add or remove nodes or components, or change a layer, a draw key, a visibility or the editor flags, while this runs
         * (checked in Debug).
         */
        void Draw();

        /// The width and height of the render output that the last Draw() drew into, in pixels; both 0 while the scene never drew (or drew with no renderer)
        Vec2 GetDrawOutputSize() const {
            return _drawOutputSize;
        }

        /**
         * @brief The place of @p node in the draw order: how many nodes Draw() draws before it. A higher rank is drawn later, so on top.
         *
         * No draw needed. After a Draw() it is read from the pass (O(1)) until the order changes (a node added, removed or moved, a layer set
         * with SceneNode::SetLayer(), a draw key, a draw group component added or removed); then, and before the first draw, it is a walk of
         * the tree, which in a scene with a draw group orders every node anew (in a list the scene keeps). A layer field written without SetLayer()
         * is seen for the asked node at once, for the ranks of the others only after the next rebuild of the draw list (the draw order itself
         * follows SetLayer()). 0 for a node that is not in this scene.
         */
        int32_t GetDrawRank(const SceneNode& node) const;

        /// Components of one node that GetInputOrder() tells apart: a later one is drawn on top. The factor of a node's rank in the key
        static constexpr int32_t kMaxComponentsPerNode = 256;

        /**
         * @brief The key of @p component in the input order of the scene: `GetDrawRank(node) * kMaxComponentsPerNode + index`, the index being its place in the node's components.
         *
         * A higher key is drawn later, so on top. Every handler of UIInput that has a place in this scene registers with it, so a canvas and
         * a scene target are asked in the order they cover each other. A component past the last place shares the key of the last one.
         */
        int32_t GetInputOrder(const IComponent& component) const;

        /// The input order key of a target in 3D: below every GetInputOrder(), since every 2D layer is drawn over the 3D pass
        static constexpr int32_t kSpatialInputOrder = -1;

        /**
         * @brief How many times Draw() started a pass; 0 while the scene never drew.
         *
         * A component that is a target of the pointer stamps it in OnDraw() and counts as drawn only while its stamp is the current pass: a node that
         * did not draw (hidden, a scene that is not active) takes no input. While it is 0 nothing was drawn at all (a test) and everything counts as drawn.
         */
        uint32_t GetDrawPass() const;

        /**
         * @brief Size of the scene's **active** view in scene units, 0 when it has none (then a unit is an output pixel).
         *
         * The default view is the XML `viewWidth`, `viewHeight`; a scene may list `viewVariants` that replace it while the render output has
         * their shape (see GetActiveView()). Everything in the scene (transforms, board origins) is in these units.
         * Before the first draw this is the default view.
         */
        float GetViewWidth() const;
        float GetViewHeight() const;

        /// The size of the default view (the XML `viewWidth`, `viewHeight`) whatever view is active, so it does not follow the output; 0 for none
        Vec2 GetDefaultViewSize() const {
            return {_viewWidth, _viewHeight};
        }

        /**
         * @brief The view the scene draws with: the default one (`index` -1, empty name) or the first variant that holds for the output.
         *
         * Decided at the start of every Draw() from the output size of that pass (SceneViewSelector::Pick), so it is right already inside
         * OnDraw(); before the first draw it is the default view. Nothing outside Draw() changes it.
         */
        ActiveSceneView GetActiveView() const;

        /// Moves up when the choice (its `index`) changes and when TakeViewFields() changes a size, never goes back
        uint32_t GetViewVersion() const;

        /// The declared view variants, read only (a tool lists them by name; a variant's index is the one `ActiveSceneView::index` carries)
        Span<const SceneViewVariant> GetViewVariants() const;

        /// Takes the view size and variants of @p from, this scene read again from its file, for a reload that keeps the object
        void TakeViewFields(const Scene& from);

        /// The `<scene>` of SceneConfig this scene was loaded from or last saved as, which a save compares the file with; empty when no file gave one
        StringView GetSourceElement() const {
            return _sourceElement;
        }

        void SetSourceElement(String text) {
            _sourceElement = eastl::move(text);
        }

        /**
         * @brief Whether the scene was built without content that a size or nesting limit cut, at its load or at an InstantiateNode()
         *
         * A save refuses such a scene: it would write what is missing as removed, also once the files are fixed. Never saved; a
         * SceneStateSnapshot carries it, so a reload takes the mark of what it read and a Stop puts back the one of the Play.
         */
        bool IsCutByLimit() const {
            return _cutByLimit;
        }

        void SetCutByLimit(bool cut) {
            _cutByLimit = cut;
        }

        /**
         * @brief The references the scene was built without, since they did not load
         *
         * A save keeps those the text of the scene writes in the file and is refused where it cannot, or where one that a node file writes
         * loads by now (SceneUnloadedReferences.h). Those of a load, of an InstantiateNode() and of a changed node file taken in. Never
         * saved; a SceneStateSnapshot carries them as it does IsCutByLimit().
         */
        Span<const UnloadedReference> GetUnloadedReferences() const {
            return _unloadedReferences;
        }

        void SetUnloadedReferences(Vector<UnloadedReference> references) {
            _unloadedReferences = eastl::move(references);
        }

        /// Records @p references, which the text of the scene does not write, as ones it was built without; one recorded already is not added again
        void AddUnloadedReferences(Vector<UnloadedReference> references);

        /// Keeps @p reason, why a save of this scene was refused, and returns a view of it that holds until the next refusal
        StringView SetSaveRefusal(String reason) {
            _saveRefusal = eastl::move(reason);
            return _saveRefusal;
        }

        /**
         * @brief A tool's override of the pick: nullopt picks by the output as always, -1 forces the default view, `i` forces the variant `i`.
         *
         * An index out of range is the same as nullopt. It is not saved and not reflected: a tool (the editor viewport) sets it right before
         * one Draw() and clears it right after, so Play mode, other passes and Update() never see it. Setting it changes nothing by itself;
         * the next Draw() picks, and bumps the version and announces the change like any other pick.
         */
        void SetViewOverride(Optional<int32_t> index);

        /**
         * @brief A tool's override of the 2D camera: while set, Draw() composes none (GetCameraTransform() is the identity).
         *
         * As SetViewOverride(): not saved, not reflected, and it changes nothing by itself until the next Draw().
         */
        void SetCamera2DIgnored(bool ignored);

        /// What one picture of a tool shows instead of the scene's own choices; a default one changes nothing
        struct ShotOverride {
            Optional<Camera3D> eye;     ///< the 3D pass looks through it, with a camera in the scene or without
            Optional<Rect> frame2D;     ///< scene units the 2D camera shows, whole and centered, instead of the scene's cameras
            bool hideScreenUI = false;  ///< canvases that are not in the world draw nothing
        };

        /// As SetViewOverride(): set for one Draw() and cleared with a default one right after
        void SetShotOverride(ShotOverride shot) {
            _shot = std::move(shot);
        }

        [[nodiscard]] const ShotOverride& GetShotOverride() const {
            return _shot;
        }

        /**
         * @brief Map a mouse position in render output pixels (window or viewport-local) to scene units.
         *
         * Uses the transform of the last Draw() (GetViewTransform()). Mouse handlers compare their event position with
         * scene geometry through these.
         */
        float ScreenToSceneX(float outputX) const;
        float ScreenToSceneY(float outputY) const;

        /**
         * @brief The transform of the last Draw(): scene units to render output pixels (`ViewTransform::ToOutput`), the 2D camera
         *        (GetCameraTransform()) and then the fit of the view; the identity before the first draw and for a scene that has neither
         *        a view size nor a camera.
         *
         * The inverse of ScreenToSceneX/Y. A tool takes a scene rectangle to the pixels of the pass that drew it.
         */
        [[nodiscard]] const ViewTransform& GetViewTransform() const;

        /// The 2D camera of the last Draw(): scene units to view units (Camera2DComponent), the identity without one
        [[nodiscard]] const ViewTransform& GetCameraTransform() const;

        /**
         * @brief True while this is the scene that SceneManager updates and draws; never for a scene no SceneManager has activated.
         *
         * Scene and input events are global, so IComponent::SubscribeInScene uses this flag to let only the active scene's components react.
         */
        bool IsActive() const;

        /// Called by SceneManager only, when the active scene changes.
        void SetActive(bool active, PassKey<SceneManager>);

        /**
         * @brief Sync the runtime hierarchy back into the serializable _nodes field.
         *        Call before saving so that nodes the editor added at runtime are included.
         *
         * A top-level node that is generated (SceneNode::IsGenerated()) is left out, with its subtree: the code that made it makes it again.
         */
        void PrepareForSave();

        SceneNode& GetRootNode();
        PoolString GetName() const;

        /// The node the id @p id names in the scope @p scope, a node of this tree: the lookup under FindReferencedNode()
        [[nodiscard]] SceneNode* FindNodeByReferenceId(const SceneNode& scope, StringView id) const;

        /// SceneIdIndex::FirstFreeNumber() over the ids of this scene; null when it has no tree
        [[nodiscard]] uint32_t* GetFirstFreeIdNumber(const SceneNode& scope, StringView base);

        /// SceneIdIndex::ForEachDuplicate() over the ids of this scene
        void ForEachDuplicateReferenceId(FunctionRef<void(SceneNode& first, SceneNode& later, PoolString id)> report) const;

        /// Makes a node under @p parent (the root when null). It is generated (SceneNode::IsGenerated()), so it is not saved unless SetGenerated(false) says an editor made it
        IntrusivePtr<SceneNode> CreateNode(PoolString name, SceneNode* parent = nullptr);

        /// The @p index of InstantiateNode() that means "after the last child"
        static constexpr size_t kAppend = (std::numeric_limits<size_t>::max)();

        /**
         * @brief Instantiates a node file at run time, with the overrides a `<node ref>` of a scene file would have
         *
         * @p reference is a `<node ref=".." name=".." layer="..">` element with the overrides of ApplyNodeOverrides, which a game writes as
         * XML text and loads with XmlDocument. It is expanded by ExpandNodeReference with the source mark, so the new node answers
         * SceneNode::GetSourceRef(), wired as a loaded node is (IComponent::OnAttached of every component) and inserted into
         * the children of @p parent at @p index; its draw and input order follow from the tree. The new
         * node is generated (SceneNode::IsGenerated()): a game spawns it, so Save does not write it.
         *
         * A reference that cannot be used, a scene that is not initialized, a @p parent that is not a live node of this scene and a call made while a
         * subtree is being removed (an OnDetached(), a script's `stop`) are one LOG_ERROR that names the scene and the reference; an empty pointer is returned and the scene is not changed. A patch of
         * the reference, or of a node file it nests, that is skipped or placed elsewhere is one LOG_WARNING and the node is made; a nested reference that cannot be used is one LOG_ERROR and the node
         * is made without it.
         *
         * @param loader Reads the node file of the reference
         * @param parent The parent node, the scene's root when null
         * @param index Place among the children of the parent, clamped to their number; kAppend is the last
         * @return The new node (also held by its parent), empty on failure
         */
        IntrusivePtr<SceneNode> InstantiateNode(pugi::xml_node reference, NodeFileLoaderRef loader, SceneNode* parent = nullptr, size_t index = kAppend);

        /// InstantiateNode() of a reference without overrides (`nodes/MahjongHud`), the node file found through the FileSystem of CoreManager (a game's `config/nodes/X.xml` wins over the engine's)
        IntrusivePtr<SceneNode> InstantiateNode(StringView ref, SceneNode* parent = nullptr, size_t index = kAppend);

        /// InstantiateNode() of a reference element with overrides, the node file found through the FileSystem of CoreManager
        IntrusivePtr<SceneNode> InstantiateNode(const XmlNode& reference, SceneNode* parent = nullptr, size_t index = kAppend);

        /**
         * @brief Puts @p node, which was never in a scene (DeserializeNode), under @p parent (the root when null) at @p index and wires it as InstantiateNode() does
         *
         * @p index is clamped to the number of children, kAppend is the last. The node keeps its flags, so the caller says whether it is generated.
         * False, with nothing changed, for an empty pointer, a node that has a parent or a scene (the root of a scene, and a node RemoveChild() took
         * out: its components were attached once) and a parent that is not in the tree of this scene. Also false, with one LOG_ERROR, while a subtree
         * of this scene is being removed.
         */
        bool InsertNode(IntrusivePtr<SceneNode> node, SceneNode* parent = nullptr, size_t index = kAppend);

        /**
         * @brief Moves @p node under @p newParent (the root when null) at @p index among its children, in this scene
         *
         * @p index counts the children of the new parent **after @p node has left its old place**, so moving a node down inside one parent to
         * index `n` puts it behind `n` of the others; it is clamped, kAppend is the last. The node keeps its components and its
         * subtree (no second `OnAttached`); its position and turn stay numbers of its parent's space, so under another parent it stands elsewhere.
         *
         * Refused, with nothing changed, and false returned: the root, a node or a parent that is not in the tree of this scene
         * (another scene, or taken out by RemoveChild()), and a parent that is the node itself or below it. Also refused, with one LOG_ERROR, while a
         * subtree of this scene is being removed.
         *
         * Rewrites no reference: one that the move takes from its node stays as written. An edit of authored content keeps them through
         * `NodeFileEdit/NodeFileReferences.h`.
         */
        bool MoveNode(SceneNode& node, SceneNode* newParent, size_t index = kAppend);

        /// Goes up at each MoveNode() that succeeds, a reorder under one parent included: who keeps something made from the shape of the tree asks it
        [[nodiscard]] uint64_t GetMoveCount() const {
            return _moveCount;
        }

        /// The system of the type T (SceneSystem) of this scene, null while nothing made one
        template <typename T>
        [[nodiscard]] T* FindSystem() const {
            return static_cast<T*>(SearchSystem(&kSceneSystemKey<T>));
        }

        /// The first SceneSystem::GetScriptObject() of the systems whose type is named @p typeName; empty for none
        [[nodiscard]] TypedRef FindScriptObject(StringView typeName) const;

        /// SceneSystem::VisitPickShapes() of every system
        void VisitPickShapes(FunctionRef<void(const IComponent&)> visit) const;

        /// SceneSystem::FindPickShape() of the first system that has a shape of @p component
        [[nodiscard]] Optional<ScenePickShape> FindPickShape(const IComponent& component, const Ray3& ray, float reach) const;

        /// The system of the type T of this scene, made as `T(*this)` on the first call
        template <typename T>
        T& GetOrMakeSystem() {
            if (T* const found = FindSystem<T>()) {
                return *found;
            }
            UniquePtr<T> made = MakeUnique<T>(*this);
            T& system = *made;
            _systems.push_back({&kSceneSystemKey<T>, eastl::move(made)});
            return system;
        }

        /**
         * @brief Copies @p node and everything below it, placed right after it among the children of its parent
         *
         * The copy is read from the node's inline XML (AppendNodeElement, DeserializeNode) and wired as InstantiateNode wires a node (`OnAttached` of every
         * component), so it shares nothing with the original. Its name is `Name (copy)`, or `Name (copy 2)` and up while
         * a sibling has it. Every copied node keeps SceneNode::GetSourceRef(), so a copied instance and the instances it holds are instances. The copy is authored
         * (not generated, whatever the original is) and leaves out the generated descendants of the original: a component that makes its
         * own children makes them again in the copy's `OnAttached`, so copying them would double them.
         *
         * @return The copy, empty for the root, for a node that is not in this scene and, with one LOG_ERROR, while a subtree of this scene is being
         * removed (nothing changed)
         */
        IntrusivePtr<SceneNode> DuplicateNode(const SceneNode& node);

        /**
         * @brief Makes a run time copy of @p source under @p parent at @p index (clamped, kAppend is the last)
         *
         * Read and wired as a DuplicateNode() copy, with ids that are free in the scope of @p parent, but generated (not saved) and called @p name, or as
         * the source when @p name is empty: no name is made per copy, so siblings may share it. The ids are numbered as CopiedIdBase::Unnumbered, and
         * @p intern makes each id and reference text of the copy. Descendants being removed are left out too.
         *
         * @return The copy, empty for the root as @p source, for a source or a parent that is not a live node of this scene, for a text that
         * @p intern refused and, with one LOG_ERROR, while a subtree of this scene is being removed (nothing changed)
         */
        IntrusivePtr<SceneNode> CopyNode(const SceneNode& source, SceneNode& parent, size_t index = kAppend, PoolString name = {}, CopiedTextIntern intern = &InternCopiedText);

        /**
         * @brief Takes @p node and what is below it out of the scene at the next safe point of Update(), so it may be asked from under any walk or pass
         *
         * At the call the subtree is marked (SceneNode::IsPendingRemoval()) and @p node is hidden; a request made while the removals run is served in
         * the same run. Nothing changes for the root, a node that is not live in this scene and a node that is marked already.
         */
        void RemoveNodeLater(SceneNode& node);

        /// @p base when no child of @p parent is called so, else `base 2`, `base 3`, ... the first one that is free
        PoolString MakeUniqueSiblingName(const SceneNode& parent, StringView base) const;

        /// Clears the editor flags (SceneNode::GetEditorFlags()) of every node of the tree, the root included. The scene editor calls it when it goes away
        void ClearEditorFlags();

        /// Called by SceneNode::RemoveChild() only, around the OnDetached() calls of a leaving subtree: in between, the calls that wire or move a node
        /// refuse (InsertNode(), MoveNode() and the like; CreateNode() does not)
        void BeginSubtreeRemoval(PassKey<SceneNode>);
        void EndSubtreeRemoval(PassKey<SceneNode>);

        /// Called by SceneNode::RemoveChild() only, before the node leaves its parent: the draw order is stale, and the components of @p node and of its descendants leave the update lists
        void NodeRemoved(SceneNode& node, PassKey<SceneNode>);

        /// Called by IComponent::SubscribeInScene() only, through RegisterSceneUpdate(): @p component joins the update list of @p kind, unless its node is not in the tree under the root (removed)
        void AddUpdater(SceneUpdateKind kind, IComponent& component, SceneUpdateInvoker invoke, PassKey<IComponent>);

        /// Called by SceneNode::RemoveComponent() only, before the component can die: @p component leaves the update lists
        void RemoveUpdaters(IComponent& component, PassKey<SceneNode>);

        /// Called by SceneNode only, to order components of one node: the next run of each list calls @p component first
        void MoveUpdatersToEnd(const IComponent& component, PassKey<SceneNode>);

        /// How many registrations the list of @p kind holds: its next run calls those whose component is enabled
        size_t GetUpdaterCount(SceneUpdateKind kind) const;

        /// Called by SceneNode::SetLayer() and SetDrawKey() only: the ranks of the last pass no longer hold
        void NodeOrderChanged(PassKey<SceneNode>);

        /// Called by SceneNode only, when @p component joins or leaves a node: the draw list no longer holds, and with a draw group the ranks do not either
        void ComponentsChanged(const IComponent& component, PassKey<SceneNode>);

        /// Called by SceneNode only, when an id or the node file of one of the tree's nodes changes
        void NodeIdsChanged(PassKey<SceneNode>);

        /// Called by SceneNode::SetVisible() and SetEditorFlags() only, on a change: the draw list no longer holds, the ranks do
        void NodeVisibilityChanged(PassKey<SceneNode>);

        /// False when the next draw pass has to rebuild the draw list: one of the changes that Draw() names was made since the last build
        bool IsDrawListValid() const;

        /// Called by SceneDrawSystem::Run() only, once the draw items are in order: writes the rank of every node (its index in SceneDrawList::items)
        void DrawRanksWritten(PassKey<SceneDrawSystem>);

        /// Called by TransformComponent only, as it composes the place of a node of this scene from its parents
        void WorldResolved(PassKey<TransformComponent>);

        /// How many places of nodes were composed; a steady frame leaves it as it is
        uint64_t GetWorldResolves() const;

        /// How many times SceneDrawSystem rebuilt the draw list; a steady frame leaves it as it is
        uint32_t GetDrawListBuilds() const;

        /// SceneDrawSystem::Run() only: the list it fills and walks
        SceneDrawList& GetDrawList(PassKey<SceneDrawSystem>);

        /// The list of the last draw pass; its `items` are the draw order, one per node
        const SceneDrawList& GetDrawList() const;

        /// Called by SceneDrawSystem::Run() only, once it has filled the draw list: the list holds until the next change
        void DrawListBuilt(PassKey<SceneDrawSystem>);

        /// Called by SceneDrawSystem::Run() only: true while the draw pass runs, when no node or component may change
        void SetDrawing(bool drawing, PassKey<SceneDrawSystem>);

    private:
        struct SystemEntry {
            const void* key = nullptr;  // &kSceneSystemKey of the type
            UniquePtr<SceneSystem> system;
        };

        [[nodiscard]] SceneSystem* SearchSystem(const void* key) const {
            for (const SystemEntry& entry : _systems) {
                if (entry.key == key) {
                    return entry.system.get();
                }
            }
            return nullptr;
        }

        /// True, after a LOG_ERROR that names @p edit, while a subtree is being removed
        bool RefusesWhileRemoving(StringView edit) const;
        /// @p node belongs to this scene and its parents lead up to the root: false for a node RemoveChild() took out, and for one made under it
        bool IsLiveNode(const SceneNode& node) const;
        /// True when following the parents from @p node ends at the root of this scene
        bool IsInTree(const SceneNode& node) const;
        void ReleaseSubtree(SceneNode& node);
        /// The removals of RemoveNodeLater(); nothing inside a nested Update(), whose caller may be walking the tree or a list
        void FlushRemovals();

        /// Moves the origin when the node of the first enabled focus is further from zero than it asks
        void ShiftOriginWhenFar();
        /// Takes @p offset off every scene position: the transforms, the components, the systems, then the event
        void ShiftOrigin(const Vec3& offset);

        /**
         * @brief Makes @p node, which has no parent yet, the child of @p parent at @p index (clamped): its references are checked, then its components
         * are attached, and only then is it among the children. Its ids are found from the first of those steps
         */
        void AttachChild(const IntrusivePtr<SceneNode>& node, SceneNode& parent, size_t index);
        /// What the end of the last ReferenceCheckHold does: checks what was inserted meanwhile, is still in the tree and is not on its way out of it
        void CheckHeldReferences();
        /// Logs what FindReferenceProblems() finds after a load in @p subtree, which has its parents, and takes in its hard assets
        void CheckReferences(SceneNode& subtree) const;
        SceneUpdateList& GetUpdateList(SceneUpdateKind kind);
        void DropUpdaters(IComponent& component);
        void PickView(float outputWidth, float outputHeight);
        /// The 2D camera of this pass over @p view, over the output for a scene without a view size
        ViewTransform FindCameraTransform(const ActiveSceneView& view) const;

        /// The order of the nodes changed: both the ranks and the draw list are stale
        void InvalidateDrawOrder();

        BE_REFLECT_FIELD PoolString _name;
        BE_REFLECT_FIELD float _viewWidth = 0.0f;
        BE_REFLECT_FIELD float _viewHeight = 0.0f;
        BE_REFLECT_FIELD Vector<SceneViewVariant> _viewVariants;
        // The top-level nodes as a load or PrepareForSave() left them. It never holds a node the tree let go, so the tree alone decides a lifetime;
        // it is complete only after PrepareForSave()
        BE_REFLECT_FIELD BE_FIELD_ATTRS(no_factory) Vector<IntrusivePtr<SceneNode>> _nodes;
        IntrusivePtr<SceneNode> _rootNode;
        ViewTransform _viewTransform;    // camera, then the fit of the view to the output; set by Draw(), read by ScreenToScene*
        ViewTransform _cameraTransform;  // the camera alone, set by Draw()
        Vec2 _drawOutputSize;
        int32_t _activeViewIndex = -1;  // index in _viewVariants, -1 the default view; set by Draw()
        Vec3d _origin;
        Vector<const OriginShiftComponent*> _originFocuses;  // in the order they were attached
        uint32_t _viewVersion = 0;
        uint32_t _announcedViewVersion = 0;  // the version Update() last sent SceneViewChangedEvent for
        Optional<int32_t> _viewOverride;     // a tool's forced view, see SetViewOverride(); never saved
        bool _camera2DIgnored = false;       // see SetCamera2DIgnored(); never saved
        ShotOverride _shot;                  // see SetShotOverride(); never saved
        bool _active = false;
        uint32_t _drawPass = 0;
        bool _drawRanksValid = false;  // SceneNode::_drawRank is what the tree says: set by the draw system, cleared by every edit of the tree
        bool _drawing = false;         // a draw pass is running: the hooks that make the list stale must not be called
        uint32_t _drawListBuilds = 0;
        uint64_t _worldResolves = 0;
        SceneDrawList _drawList;
        mutable SceneDrawList _rankList;  // where GetDrawRank() orders a scene with a draw group while the ranks are stale
        mutable SceneIdIndex _ids;        // built by the first reference looked up after a change
        uint32_t _referenceCheckHolds = 0;
        Vector<IntrusivePtr<SceneNode>> _uncheckedNodes;   // inserted under a ReferenceCheckHold
        Vector<IntrusivePtr<SceneNode>> _pendingRemovals;  // of RemoveNodeLater(); keeps its capacity
        uint32_t _updateDepth = 0;                         // Update() calls on the stack
        uint32_t _removingSubtrees = 0;                    // subtrees being told OnDetached(), one inside another
        SceneUpdateList _frameUpdaters;
        SceneUpdateList _fixedUpdaters;
        SceneUpdateList _simulationUpdaters;
        Vector<SystemEntry> _systems;  // in the order they were made
        String _sourceElement;         // see GetSourceElement(); never saved
        bool _cutByLimit = false;      // see IsCutByLimit()
        Vector<UnloadedReference> _unloadedReferences;
        String _saveRefusal;  // see SetSaveRefusal()
        uint64_t _moveCount = 0;
        bool _drawListValid = false;  // what the draw list was built from still holds: cleared by every edit of the tree, of the components of a node and of what hides a node
    };

}  // namespace BECore
