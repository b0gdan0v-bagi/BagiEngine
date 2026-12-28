#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventsByName.h>
#include <LuauHost/LuauRef.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptElements.h>
#include <LuauHost/ScriptMessages.h>
#include <LuauHost/ScriptNodes.h>
#include <LuauHost/ScriptProfiler.h>
#include <LuauHost/ScriptSpawner.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ComponentScriptObject;
    class IComponent;
    class Scene;
    class ScriptComponent;
    class ScriptRuntime;

    /// The source of the script at the virtual @p path, or why there is none
    [[nodiscard]] std::expected<String, String> ReadScriptSource(StringView path);

    /// What reading the file of a class again came to
    CORE_ENUM(ScriptReadResult, uint8_t, Unchanged, Swapped, Refused, Missing)

    /**
     * @brief The script file of one path as the components of a scene share it, dropped with the last of them
     *
     * It holds the class its chunk gave, or why there is none yet, and watches the file while it lives.
     */
    class ScriptClass final : public RefCountedNonAtomic {
    public:
        ScriptClass(IntrusivePtr<ScriptRuntime> runtime, String path);
        ~ScriptClass() override;

        [[nodiscard]] ScriptRuntime& GetRuntime() const {
            return *_runtime;
        }

        [[nodiscard]] const String& GetPath() const {
            return _path;
        }

        /// Whether a read of the file gave a class
        [[nodiscard]] bool IsLoaded() const {
            return static_cast<bool>(_table);
        }

        /// Empty until IsLoaded(); a later read that fails leaves it as it was
        [[nodiscard]] const LuauRef& GetTable() const {
            return _table;
        }

        /// Why the last read of the file could not be used, empty when it is what runs
        [[nodiscard]] const String& GetReadError() const {
            return _readError;
        }

        /// Goes up each time the code is replaced
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

        [[nodiscard]] std::expected<bool, String> HasMethod(ScriptHook hook) const;

        /// The profile row of @p hook of this file, looked up once
        [[nodiscard]] ScriptHookProfile& ProfileOf(ScriptHook hook);
        /// Of the handlers of this file for the events of the type @p event
        [[nodiscard]] ScriptHookProfile& ProfileOf(const TypeInfo& event);
        /// Of what another script hands over to one of this file
        [[nodiscard]] ScriptHookProfile& ProfileOf(ScriptMessageRow row);

        /// @p user is told of each read that changed the code or the read error
        void AddUser(ScriptComponent& user);
        void RemoveUser(ScriptComponent& user);

    private:
        friend class ScriptRuntime;

        // First, so destroyed last: the table is released into its VM
        IntrusivePtr<ScriptRuntime> _runtime;
        String _path;
        /// The text `_table` was made from
        String _source;
        String _readError;
        LuauRef _table;
        uint32_t _version = 0;
        /// Null until first asked for
        Array<ScriptHookProfile*, EnumUtils<ScriptHook>::Count()> _hookProfiles{};
        HashMap<const TypeInfo*, ScriptHookProfile*> _eventProfiles;
        Array<ScriptHookProfile*, EnumUtils<ScriptMessageRow>::Count()> _messageProfiles{};
        Vector<ScriptComponent*> _users;
        /// Last, so ended first: its callback reads the file into the members above
        FileWatchHandle _watch;
    };

    /// The running script of one component; it keeps the VM it lives in, so a call in progress survives the death of the scene
    class ScriptInstance final : public RefCountedNonAtomic {
    public:
        ScriptInstance(IntrusivePtr<ScriptRuntime> runtime, ScriptComponent& owner, IntrusivePtr<ScriptClass> scriptClass, LuauRef self, uint32_t id);
        ~ScriptInstance() override;

        // Each call of a hook or a handler is counted by the script profile. `stop`, `save` and `restore` are of a removal or a
        // reload, which cannot wait for a frame with budget left: they are under the per-call limit only
        /// With @p sealed an `__index` that the lookup runs may not edit the tree, which a lookup of `stop` never may
        [[nodiscard]] std::expected<bool, String> HasMethod(ScriptHook hook, bool sealed = false);
        [[nodiscard]] std::expected<void, String> Call(ScriptHook hook);
        [[nodiscard]] std::expected<void, String> Call(ScriptHook hook, double argument);
        [[nodiscard]] std::expected<void, String> Call(ScriptHook hook, const LuauRef& argument);
        /// The first result of the method, empty for `nil`. With @p sealed the script may not edit the tree from it, as in `stop`
        [[nodiscard]] std::expected<LuauRef, String> CallForValue(ScriptHook hook, bool sealed = false);

        /// Calls a handler of `self:on` with the instance and the fields of the event
        [[nodiscard]] std::expected<void, String> CallWithEvent(const LuauRef& function, const EventView& event);

        /// Calls a listener of `self:listen` with the instance and what was sent
        [[nodiscard]] std::expected<void, String> CallListener(const LuauRef& function, LuauArguments arguments);

        /// Whether `self` has a function @p name, inherited ones too
        [[nodiscard]] std::expected<bool, String> HasFunction(StringView name);
        /// `node:call` of this instance; see `LuauVm::CallForAll`
        [[nodiscard]] std::expected<int, String> CallForAll(StringView method, LuauArguments arguments);

        /// Whether the frame has no script budget left, so that no hook or handler is to be called; see `ScriptRuntime`
        [[nodiscard]] bool IsFrameSpent();
        /// Whether the last call of the VM went over its memory cap
        [[nodiscard]] bool RanOutOfMemory() const;

        /// Makes @p value the member @p name of `self`; see `LuauVm::SetMember`
        [[nodiscard]] std::expected<void, String> SetMember(StringView name, const ScriptValue& value);
        /// The same of the node value of @p node, which is in the live tree, `nil` for null
        [[nodiscard]] std::expected<void, String> SetNodeMember(StringView name, SceneNode* node);
        /// The same of a new list of the node values of @p nodes
        [[nodiscard]] std::expected<void, String> SetNodeListMember(StringView name, const Vector<SceneNode*>& nodes);

        /// `self:on`: `stale_handle` once the instance is closed, `limit_exceeded` past what an instance holds
        [[nodiscard]] std::expected<void, ScriptError> Subscribe(Optional<ScriptHandle> object, StringView event, LuauRef handler);
        /// `self:listen`, under the same limit as `self:on`
        [[nodiscard]] std::expected<void, ScriptError> Listen(StringView name, LuauRef handler);
        /// Ends the subscriptions for good: no event reaches the instance any more. From a handler too
        void Close();

        [[nodiscard]] const String& GetPath() const {
            return _class->GetPath();
        }

        [[nodiscard]] ScriptComponent& GetOwner() const {
            return _owner;
        }

        /// The table that is `self` of its hooks and handlers
        [[nodiscard]] const LuauRef& GetSelf() const {
            return _self;
        }

        [[nodiscard]] ScriptRuntime& GetRuntime() const {
            return *_runtime;
        }

        /// Which of the frame hooks the instance has; asked once, after `start`
        bool hasUpdate = false;
        bool hasFixedUpdate = false;

    private:
        friend class ScriptRuntime;

        [[nodiscard]] std::expected<void, ScriptError> CheckMaySubscribe() const;

        // First, so destroyed last: the references below are released into its VM
        IntrusivePtr<ScriptRuntime> _runtime;
        IntrusivePtr<ScriptClass> _class;
        LuauRef _self;
        ScriptComponent& _owner;
        uint32_t _id = 0;
        bool _closed = false;
        /// Held by the messages of the runtime too, until Close()
        Vector<IntrusivePtr<ScriptListener>> _listening;
        /// Last, so ended first: its handlers call into the members above
        EventSubscriptions _events;
    };

    /// The VM of one scene's scripts with the host they reach objects through, their classes and the components they asked for
    class ScriptRuntime final : public RefCountedNonAtomic, public ILuauInstanceHost, public ILuauNodeHost {
    public:
        /// @p scene is borrowed until ReleaseHandles()
        explicit ScriptRuntime(Scene& scene);
        ~ScriptRuntime() override;

        /**
         * @brief The class of the script at @p path: the one already held, else a new one. The chunk may run here
         *
         * A class that is not loaded is read again, so ask IsLoaded() of what comes back. The caller that keeps it adds itself as a user.
         */
        [[nodiscard]] IntrusivePtr<ScriptClass> GetClass(StringView path);

        /// Reads the file of @p scriptClass again and replaces the code when the text changed and runs; a failure is logged and keeps the old code
        ScriptReadResult Reload(ScriptClass& scriptClass);

        /// Appends the classes held, of @p path only when one is given
        void CollectClasses(Vector<IntrusivePtr<ScriptClass>>& out, Optional<StringView> path) const;

        /// A new instance of @p scriptClass, which has to be loaded, for @p owner
        [[nodiscard]] std::expected<IntrusivePtr<ScriptInstance>, String> CreateInstance(ScriptComponent& owner, IntrusivePtr<ScriptClass> scriptClass);

        [[nodiscard]] LuauVm& GetVm() {
            return _vm;
        }

        [[nodiscard]] ScriptHost& GetHost() {
            return _host;
        }

        /// Whether the running frame has no script budget left; the first such ask of a frame warns
        [[nodiscard]] bool IsFrameSpent();

        /// Whether code that may not edit the tree is on the stack: a `stop` hook, or a `save` that a state dump calls
        [[nodiscard]] bool IsSealed() const {
            return _sealed != 0;
        }

        /// Whether a load of a state dump is starting or restoring scripts (ScriptLoadScope)
        [[nodiscard]] bool IsLoading() const {
            return _loading != 0;
        }

        /// The scene is going: ends the handles of the components (a held component holds its instance, which holds this) and reaches no node any more
        void ReleaseHandles();

        /// Spawned nodes may be in the scene that no call here made (a load of a state dump): the next spawn counts them from the tree
        void RecountSpawned() {
            _spawner.MarkStale();
        }

        std::expected<Optional<ScriptHandle>, ScriptError> FindComponent(uint32_t instance, Optional<StringView> path, StringView type, Optional<StringView> script) override;
        std::expected<Optional<ScriptHandle>, ScriptError> FindSceneSystem(uint32_t instance, StringView name) override;
        std::expected<void, ScriptError> Subscribe(uint32_t instance, Optional<ScriptHandle> object, StringView event, LuauRef handler) override;
        std::expected<void, ScriptError> Listen(uint32_t instance, StringView name, LuauRef handler) override;
        std::expected<void, ScriptError> Emit(uint32_t instance, StringView name, LuauArguments arguments) override;

        ILuauNodeHost* GetNodeHost() override {
            return this;
        }

        std::expected<Optional<uint64_t>, ScriptError> FindNode(uint32_t instance, Optional<StringView> path) override;
        std::expected<Optional<uint64_t>, ScriptError> FindBelow(SceneNode& from, StringView path) override;
        uint64_t HandOut(SceneNode& node) override;
        void HandOutById(uint64_t node) override;
        SceneNode* ResolveNode(uint64_t node) override;
        std::expected<Optional<ScriptHandle>, ScriptError> ComponentOf(SceneNode& node, StringView type, Optional<StringView> script) override;
        std::expected<int, ScriptError> CallScript(uint64_t node, Optional<StringView> script, StringView method, LuauArguments arguments) override;
        std::expected<Optional<ScriptHandle>, ScriptError> ElementOf(SceneNode& node, StringView name) override;
        std::expected<Optional<ScriptHandle>, ScriptError> ElementComponent(ScriptHandle element, StringView type) override;
        std::expected<void, ScriptError> RemoveNode(uint64_t node) override;
        std::expected<uint64_t, ScriptError> SpawnNode(uint32_t instance, StringView file, const ScriptNodeRef& parent, Optional<StringView> name) override;
        std::expected<uint64_t, ScriptError> CloneNode(uint32_t instance, const ScriptNodeRef& source, const ScriptNodeRef& parent, Optional<StringView> name) override;

        SceneNode* FindNode(NodeId id) override;
        Optional<NodeId> HandOutNode(SceneNode& node) override;
        Optional<ScriptHandle> HandOutComponent(IComponent& component) override;

    private:
        friend class ScriptCallScope;
        friend class ScriptClass;
        friend class ScriptInstance;
        friend class ScriptLoadScope;

        struct Followed {
            ScriptHandle handle;
            IntrusivePtr<ComponentScriptObject> object;
        };

        /// How many handles are kept before the dead ones are first looked for
        static constexpr size_t kMinPruneSize = 64;

        /// Reload() without the log
        ScriptReadResult Read(ScriptClass& scriptClass);
        /// The one handle of @p component
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> HandleOf(IComponent& component);
        void PruneHandles();
        /// The budget a method call of @p hook counts against
        [[nodiscard]] LuauAllowance AllowanceOf(ScriptHook hook) const;
        /// `not_callable` while a `stop` hook runs, which is inside a removal, while a state dump calls `save`, and for the code of an instance that has ended
        [[nodiscard]] std::expected<void, ScriptError> CheckMayEditTree() const;
        /// What `spawn` and `clone` check before they look at their arguments: the scene of @p instance, with the call counted
        [[nodiscard]] std::expected<Scene*, ScriptError> BeginSpawn(uint32_t instance, Optional<StringView> name);
        /// The node at @p path below @p from, @p from itself for an empty one; null for none and for one being removed
        [[nodiscard]] std::expected<SceneNode*, ScriptError> NodeAt(SceneNode& from, StringView path);
        /// The node @p node names, which is in @p scene; @p what says which argument it is
        [[nodiscard]] std::expected<SceneNode*, ScriptError> NodeNamed(Scene& scene, const ScriptNodeRef& node, StringView what);
        /// `limit_exceeded` when @p nodes more would be over the spawned nodes @p scene may hold
        [[nodiscard]] std::expected<void, ScriptError> CheckRoom(Scene& scene, size_t nodes);

        /// Null once the scene is gone
        Scene* _scene = nullptr;
        ScriptHost _host;
        LuauVm _vm;
        ScriptMessages _messages;
        /// The classes alive, by path
        HashMap<String, ScriptClass*> _classes;
        /// The instances alive, by the number their built-in methods give
        HashMap<uint32_t, ScriptInstance*> _instances;
        HashMap<const IComponent*, Followed> _followed;
        size_t _pruneAt = kMinPruneSize;
        /// The one handle of each scene system a script asked for, by the type of its script object
        HashMap<const TypeInfo*, ScriptHandle> _systemHandles;
        ScriptElements _elements{_host};
        ScriptNodes _nodes;
        ScriptSpawner _spawner;
        /// The instance whose hook or handler runs, the innermost one; null between calls
        const ScriptInstance* _current = nullptr;
        /// The calls on the stack whose code may not edit the tree: a `stop`, and a `save` of a state dump
        uint32_t _sealed = 0;
        /// The ScriptLoadScope objects alive
        uint32_t _loading = 0;
        uint32_t _lastInstance = 0;
        /// The frame whose spent budget was last warned of
        uint64_t _warnedFrame = 0;
        /// The names of the last node path, kept so that `find` allocates nothing
        String _segment;
        /// The script components CallScript() goes through, one run above another for calls inside calls; kept so that a call allocates nothing
        Vector<IntrusivePtr<ScriptComponent>> _called;
    };

    /// While one lives, the runtime is starting or restoring scripts for a load of a state dump: many run in one frame, so neither budget of a frame counts them
    class ScriptLoadScope {
    public:
        explicit ScriptLoadScope(ScriptRuntime& runtime) : _runtime(runtime) {
            ++_runtime._loading;
        }

        ~ScriptLoadScope() {
            --_runtime._loading;
        }

        ScriptLoadScope(const ScriptLoadScope&) = delete;
        ScriptLoadScope& operator=(const ScriptLoadScope&) = delete;

    private:
        ScriptRuntime& _runtime;
    };

    /// The scripts of one scene
    class ScriptSystem final : public SceneSystem {
    public:
        explicit ScriptSystem(Scene& scene);
        ~ScriptSystem() override;

        /// Keeps no positions of its own: a script that does hears SceneOriginShiftedEvent
        void OnOriginShift(const OriginShift& /*shift*/) override {}

        [[nodiscard]] ScriptRuntime& GetRuntime() {
            return *_runtime;
        }

    private:
        IntrusivePtr<ScriptRuntime> _runtime;
    };

}  // namespace BECore
