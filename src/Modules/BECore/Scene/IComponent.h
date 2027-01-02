#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneUpdateList.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <type_traits>

namespace pugi {
    class xml_node;
}

namespace BECore {

    class ComponentProblems;
    class IDeserializer;
    class ISerializer;
    class JsonWriter;
    class Mat4;
    struct OriginShift;
    class RunStateNotes;
    class Scene;
    class SceneNode;
    struct ClassMeta;

    namespace SceneEvents {
        struct SceneUpdateEvent;
        struct SceneFixedUpdateEvent;
        struct SceneSimulationEvent;
    }  // namespace SceneEvents

    class IComponent : public RefCounted, public SubscriptionHolder {
        BE_CLASS(IComponent, FACTORY_BASE)
    public:
        /// The name `_enabled` is saved, loaded and written by name under
        static constexpr StringView kEnabledFieldName = "enabled";

        IComponent() = default;
        ~IComponent() override = default;

        BE_CPP_ONLY("engine: the loaders, once the fields are read") virtual void Initialize() {}

        /**
         * @brief Called when the component is attached to a node, with GetNode() and GetScene() ready: by the wiring of a scene (after deserialization) and AddComponent (runtime).
         *
         * Use Initialize() for reflection hooks (it runs even when there is no node), OnAttached() for node-dependent setup (event subscriptions, resource lookups).
         * A component that updates registers in an update list of its scene from here (SubscribeInScene of SceneUpdateEvent, SceneFixedUpdateEvent or
         * SceneSimulationEvent); it leaves the list with its node (SceneNode::RemoveChild) or by SceneNode::RemoveComponent.
         */
        BE_CPP_ONLY("engine: the scene wiring and AddComponent") virtual void OnAttached() {}

        /**
         * @brief The last call while the component is in the live tree of its scene: GetNode() and GetScene() still answer and the tree is still whole
         *
         * Called once for an attached component that leaves that tree: by SceneNode::RemoveComponent (also the replacement inside AddComponent), by
         * SceneNode::RemoveChild for every component of the removed subtree, and by the destructor of the scene for every component of the tree, before
         * the nodes forget the scene and the systems of the scene (SceneSystem) die. Not by Scene::MoveNode. Outside the live tree
         * (SceneNode::TryGetScene() null: a node never wired, or in a subtree RemoveChild() took out) nothing calls it, so a component that registers
         * itself somewhere in OnAttached() asks that first. The handler does not edit the tree: it adds, removes and moves no node and no component.
         * While a subtree is told, its scene refuses an insert or a move (Scene::InsertNode() and the calls like it).
         */
        BE_CPP_ONLY("engine: the removal of a component, a node or a scene") virtual void OnDetached() {}

        /**
         * @brief Called after a field of this component was written by name from outside (`scene_set`, a list edit of the scene history, an undo); @p field is the
         * serialized name of the top-level field, empty when the writer does not say which (WantsInspectorWrites()).
         *
         * A component that keeps something made from a field makes it again here. A field that is read when it is used needs nothing.
         */
        BE_CPP_ONLY("engine: the writers of a field by name") virtual void OnPropertyWritten(StringView /*field*/) {}

        /**
         * @brief True when the inspector has to call OnPropertyWritten({}) after its generic editor changed a field
         *
         * That editor writes the fields past the setters. For a component that keeps something made from them and cannot see the write otherwise.
         */
        BE_CPP_ONLY("engine: the inspector") virtual bool WantsInspectorWrites() const {
            return false;
        }

        /**
         * @brief Appends the paths of the assets this component loads once it is attached, for who makes a node at run time and loads them first
         *
         * Asked of a deserialized component that is attached to nothing (TryGetNode() is null), so it reads its fields alone. An empty path and one
         * appended twice are ignored. The assets of `AssetRef` fields are found without it (CollectHardAssets, SceneReferences.h).
         */
        BE_CPP_ONLY("engine: streaming loads the assets of a piece first") virtual void CollectAssets(Vector<PoolString>& /*assets*/) const {}

        /**
         * @brief Does ahead and off the main thread what the attach and the first draw of this component would do in their frames; whether it is done
         *
         * Asked every update, until true, of a component whose node is in no scene and whose assets are loaded, by who will put the node into
         * @p scene (PrepareSubtree()). @p node is the component's, which GetNode() does not know yet, and @p world is where it will stand there. The
         * attach takes what was made only if it still is what the component asks for, and does the rest itself: also of a component nobody asked, or
         * that was attached before this was true. Destroying the component gives up. A call that starts nothing allocates nothing.
         */
        BE_CPP_ONLY("engine: PrepareSubtree") virtual bool PrepareAttach(Scene& /*scene*/, const SceneNode& /*node*/, const Mat4& /*world*/) {
            return true;
        }

        /**
         * @brief Adds to @p problems what is wrong with where this component stands, for a check of content (`content_validate`)
         *
         * @p node holds the component, which only reads. In the check of a node file the node is in no scene (SceneNode::TryGetScene() is null) and
         * nothing is attached (TryGetNode() is null), so everything is asked of @p node, whose parents lead up to the node of the file. Asked of a
         * disabled component too. A file the component names is looked up in `ComponentProblems::GetFiles()`, which is null when the check has no
         * file system.
         */
        BE_CPP_ONLY("engine: content_validate") virtual void ReportProblems(const SceneNode& /*node*/, ComponentProblems& /*problems*/) const {}

        /**
         * @brief Writes into the open object of a `scene_get` answer the member `live`: what the component has reached at run time where its fields do
         * not say it, or nothing
         *
         * The keys of the object are written in byte order. It is no part of a snapshot, which has to go back through `scene_put`.
         */
        BE_CPP_ONLY("engine: scene_get") virtual void WriteLiveMember(JsonWriter& /*writer*/) const {}

        /**
         * @brief Whether the serialized field @p field goes into a scene file; @p field is its serialized name. May depend on the component's state.
         *
         * False only for a field the component makes again from another one when it is attached, so a file holds no second copy of it. Reflection (`scene_get`, the
         * inspector, the cook) still sees every field.
         */
        BE_CPP_ONLY("engine: scene saving and snapshots") virtual bool IsFieldSaved(StringView /*field*/) const {
            return true;
        }

        /**
         * @brief Takes out of @p fields, what a save that leaves out defaults writes for this component, the defaults of the objects inside its fields
         *
         * The component's own fields that are defaults are left out before the call; one that holds objects of a factory overrides it.
         */
        BE_CPP_ONLY("engine: scene saving") virtual void DropNestedDefaults(pugi::xml_node fields) const;

        /**
         * @brief Writes for a state dump what this component holds at run time outside its reflected fields (`Dump/CLAUDE.md`, "Run state"); nothing by default
         *
         * Asked of an attached component. What it holds and cannot write it names in @p notes. The attributes `type` and `index` of the object written are the dump's.
         */
        BE_CPP_ONLY("engine: the state dump") virtual void SaveRunState(ISerializer& /*serializer*/, RunStateNotes& /*notes*/) {}

        /**
         * @brief Reads what SaveRunState() wrote into a detached component of this class that has the dumped fields, which only keeps the values
         *
         * The text is untrusted. False, or an error of the reader, refuses the whole dump with the live app untouched, so a component that writes a run state
         * overrides this one.
         */
        BE_CPP_ONLY("engine: the load of a state dump") virtual bool ReadRunState(IDeserializer& /*deserializer*/) {
            return false;
        }

        /**
         * @brief Starts again on the live component what @p dumped, of the same class, read as running
         *
         * Called once its node holds the dumped values and before the generated nodes below that node are matched, so a node made here
         * takes the place of a dumped one. Only with a run state in the dump, and before ApplyRunState(). It may edit the tree as the
         * component may in a playing scene.
         */
        BE_CPP_ONLY("engine: the load of a state dump") virtual void StartRunState(const IComponent& /*dumped*/) {}

        /**
         * @brief Takes over on the live component what @p dumped, of the same class, read; once every node of every dumped scene stands, in tree order
         *
         * Called only when the dump holds a run state of the component: one that has to learn that there is nothing writes it so.
         */
        BE_CPP_ONLY("engine: the load of a state dump") virtual void ApplyRunState(const IComponent& /*dumped*/) {}

        /**
         * @brief Draw this component. Called once per frame while its scene is the active one, in the draw order of Scene::Draw().
         *
         * A component that draws itself overrides it and does not subscribe to an event for drawing: the order of event handlers is not
         * defined. QuadRendererComponent and SpriteRendererComponent have no OnDraw(): SceneDrawSystem draws them from their fields, at the
         * place of the component in the node. Draw only, never change game state here, and never add or remove nodes or components, set a
         * layer or the editor flags: the draw list holds raw pointers to the components and is rebuilt only after such a change, so it
         * would be walked while stale (checked in Debug).
         */
        BE_CPP_ONLY("engine: Scene::Draw()") virtual void OnDraw() {}

        /**
         * @brief Whether OnDraw() does anything. The draw list asks once per rebuild, never per frame, and a component that says false has no entry in it.
         *
         * True is the safe default: a component that overrides OnDraw() needs nothing here. The built-ins that never draw (and the renderers,
         * which SceneDrawSystem draws itself) say false.
         */
        BE_CPP_ONLY("engine: the draw list") virtual bool HasOnDraw() const {
            return true;
        }

        /**
         * @brief Whether the component makes the subtree of its node one block of the draw order (Scene::Draw()), asleep or not
         *
         * Asked whenever the draw order is built, like HasOnDraw(), so an attached component keeps one answer.
         */
        BE_CPP_ONLY("engine: the draw order") virtual bool IsDrawGroup() const {
            return false;
        }

        /// Whether the component places or draws something in the 3D world, so the node's transform matters in all three dimensions (`Scene/Spatial/`)
        BE_CPP_ONLY("engine: the origin shift and the inspector") [[nodiscard]] virtual bool IsSpatial() const {
            return false;
        }

        /**
         * @brief True when the node of the component is laid out on the screen, so its position is no place in the world: an origin shift leaves
         * the topmost transform at or above that node, unless something on the transform's node or below it IsSpatial()
         */
        BE_CPP_ONLY("engine: the origin shift") [[nodiscard]] virtual bool KeepsPlaceOnOriginShift() const {
            return false;
        }

        /**
         * @brief The scene's origin moved: every scene position lost `shift.offset` (`Scene/Origin/CLAUDE.md`)
         *
         * The transforms moved already, so only what the component keeps in scene positions itself moves here. Called for every component of the
         * tree, disabled ones too. The handler does not edit the tree.
         */
        BE_CPP_ONLY("engine: the origin shift") virtual void OnOriginShift(const OriginShift& /*shift*/) {}

        /**
         * @brief The node and the scene of an attached component. Both assert where the matching TryGet is null.
         *
         * A component is detached before it is attached, after SceneNode::RemoveComponent (also the replacement inside AddComponent) and once its node
         * died; code that may run on a detached one (a public method somebody who still holds it calls, a handler after it removed itself or its node)
         * asks TryGetNode() / TryGetScene(). A destructor runs detached.
         */
        BE_CPP_ONLY("a call carries no Scene") Scene& GetScene() const;
        BE_CPP_ONLY("engine: code that holds the component; a script starts from self") SceneNode& GetNode() const;

        /**
         * @brief False while the component sleeps: a saved state (`enabled="false"`), true unless a file or SetEnabled() says otherwise
         *
         * A sleeping component is skipped by the update lists and by its SubscribeInScene handlers, Scene::Draw() leaves it out
         * (OnDraw(), the quad or sprite drawn from its fields, the clip of a ClipRectComponent) and it takes no mouse input. It is still initialized
         * and attached, gets OnPropertyWritten() and its plain Subscribe handlers (one that cares asks here), and answers the calls of code:
         * SceneNode::GetComponent() returns it.
         */
        BE_FUNCTION [[nodiscard]] bool IsEnabled() const {
            return _enabled;
        }

        /// The one write of the flag at run time: calls OnEnabledChanged() when it changes. Works on a detached component too
        BE_FUNCTION void SetEnabled(bool enabled);

        /**
         * @brief Whether a node may hold more than one component of this class
         *
         * Those of one node that say true update in their order on the node (SceneNode::GetComponents()). Of any other class a node keeps one.
         */
        BE_CPP_ONLY("engine: the editor, saving and the control API") virtual bool AllowsSeveral() const {
            return false;
        }

        /// What tells a component from the others of its class on its node, for a person: the file of a script. Empty for none
        BE_CPP_ONLY("engine: the editor and content_validate") virtual StringView GetInstanceLabel() const {
            return {};
        }

        /// False for a component with nothing to switch off: an editor offers no way to disable it
        BE_CPP_ONLY("engine: the editor and scene_set") virtual bool CanBeDisabled() const {
            return true;
        }

        /// The node, or null while the component is detached
        BE_CPP_ONLY("engine: code that may hold a detached component; a script cannot call one") [[nodiscard]] SceneNode* TryGetNode() const {
            return _node;
        }

        /// The scene of the node, or null while the component is detached and once the scene died. A node taken out by SceneNode::RemoveChild keeps its scene
        BE_CPP_ONLY("a call carries no Scene") [[nodiscard]] Scene* TryGetScene() const;

        /// True while this component's scene is the active one (see Scene::IsActive()). False without a scene (TryGetScene()).
        BE_CPP_ONLY("engine: SubscribeInScene filters its handlers by it") bool IsSceneActive() const;

    protected:
        /// Called by SetEnabled() after the flag changed, never by a load: for what a component keeps going between the calls the engine skips
        virtual void OnEnabledChanged() {}

        /**
         * @brief Subscribe to a global event, but run @p Handler only while this component is enabled and its scene is active.
         *
         * Scene and input events are global: every loaded scene's components receive them, not just the active scene's. Use this instead
         * of Subscribe for any handler that reads input or changes game state; plain Subscribe is for handlers that must run whichever
         * scene is active. Drawing is not an event: override OnDraw().
         *
         * SceneEvents::SceneUpdateEvent, SceneFixedUpdateEvent and SceneSimulationEvent are not delivered through the global channel: the component joins the
         * update list of its scene, which Scene::Update() runs. That needs the scene,
         * so call it from OnAttached(); without one (Initialize(), a removed component) the event goes through the channel with the per-call
         * filter below, and a hand SceneEvents::SceneUpdateEvent::Emit() reaches only that kind of subscriber. The component leaves the list when it leaves
         * its node (SceneNode::RemoveComponent, RemoveChild); a node that only moves stays. For every other event the connection is
         * permanent and only the call is filtered, so switching the active scene never connects or disconnects anything.
         *
         * The lists run only while the scene is active, read once at the start of Scene::Update(): an inactive scene updates no component, and a
         * handler that switches the active scene does not cut the pass. A disabled component is passed over. The last registered runs first; the
         * components of a node whose class allows several (AllowsSeveral()) register anew, the last of the node first, when one joins or moves
         * (inside a pass: after it), so they run in node order. A handler may add and remove nodes and components: a component it adds first runs in
         * the next pass (Scene::Update() says what a pass is), and one it removes or disables that has not run yet does not run.
         *
         * Connecting or disconnecting from inside a handler is tolerated, but the order of delivery after it is not a contract (Events/CLAUDE.md).
         */
        template <typename Event, auto Handler, typename T>
        void SubscribeInScene(T* instance) {
            constexpr bool isFrame = std::is_same_v<Event, SceneEvents::SceneUpdateEvent>;
            constexpr bool isFixed = std::is_same_v<Event, SceneEvents::SceneFixedUpdateEvent>;
            constexpr bool isSimulation = std::is_same_v<Event, SceneEvents::SceneSimulationEvent>;
            if constexpr (isFrame || isFixed || isSimulation) {
                if (TryGetScene() != nullptr) {
                    ASSERT(static_cast<IComponent*>(instance) == this);
                    constexpr SceneUpdateKind kind = isFrame ? SceneUpdateKind::Frame : (isFixed ? SceneUpdateKind::Fixed : SceneUpdateKind::Simulation);
                    RegisterSceneUpdate(kind, &InvokeSceneUpdate<Event, Handler, T>);
                    return;
                }
            }
            Subscribe<Event, &InvokeInActiveScene<Event, Handler, T>>(instance);
        }

        SceneNode* _node = nullptr;

    private:
        friend class SceneNode;

        // Both invokers read the flag at each call, so a component disabled in the middle of a pass does not run and keeps its place
        template <typename Event, auto Handler, typename T>
        static void InvokeInActiveScene(T* self, const Event& event) {
            const IComponent& component = *self;
            if (component._enabled && component.IsSceneActive()) {
                (self->*Handler)(event);
            }
        }

        template <typename Event, auto Handler, typename T>
        static void InvokeSceneUpdate(IComponent* self, const void* event) {
            if (self->_enabled) {
                (static_cast<T*>(self)->*Handler)(*static_cast<const Event*>(event));
            }
        }

        /// Adds this component to the update list of its scene (SubscribeInScene only); needs a scene
        void RegisterSceneUpdate(SceneUpdateKind kind, SceneUpdateInvoker invoke);

        /// Hidden from the generic editor and the by-name write, which would pass SetEnabled() by
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) bool _enabled = true;
        bool _toldDetached = false;  // OnDetached() ran since the last OnAttached()
    };

    /// IComponent::AllowsSeveral() of the class of @p meta, false where no object of it can be made. It makes a new object of the class to ask it
    [[nodiscard]] bool AllowsSeveral(const ClassMeta& meta);

}  // namespace BECore
