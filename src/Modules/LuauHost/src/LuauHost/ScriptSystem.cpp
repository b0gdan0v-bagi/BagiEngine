#include "ScriptSystem.h"

#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/ScriptComponent.h>
#include <LuauHost/ScriptDeclarations.h>

namespace BECore {

    namespace {

        /// What a rescan of the file watcher names as the consumer of a script
        constexpr StringView kWatchConsumer = "ScriptSystem";

        /// What an error of a called method keeps of its message
        constexpr size_t kMaxCalledErrorBytes = 1024;

        /// Whether the byte at @p at continues a UTF-8 sequence, so that a text is not to be cut before it
        bool IsInsideSequence(StringView text, size_t at) {
            return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0U) == 0x80U;
        }

        /// The first component of @p node in node order that runs the file @p script, null for none
        ScriptComponent* ScriptOf(const SceneNode& node, StringView script) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (ScriptComponent* const found = AsScript(*component); found != nullptr && StringView(found->_script) == script) {
                    return found;
                }
            }
            return nullptr;
        }

        /// An error that came up a chain of calls grows at each: its start says where the called method failed, its end what did
        String Shortened(StringView message) {
            if (message.size() <= kMaxCalledErrorBytes) {
                return String(message);
            }
            size_t head = kMaxCalledErrorBytes / 2;
            size_t tail = message.size() - kMaxCalledErrorBytes / 2;
            while (head > 0 && IsInsideSequence(message, head)) {
                --head;
            }
            while (IsInsideSequence(message, tail)) {
                ++tail;
            }
            return Format("{} ... {}", message.substr(0, head), message.substr(tail));
        }

        StringView NameOf(const SceneNode* node) {
            return node != nullptr ? node->GetName().ToStringView() : StringView("<removed>");
        }

    }  // namespace

    /// A component as a script holds it: there while it is attached to a node of a live tree that is not being removed, and told of what a script writes
    class ComponentScriptObject final : public IScriptObject {
    public:
        explicit ComponentScriptObject(IComponent& component) : _component(&component) {}

        TypedRef Resolve() override {
            const SceneNode* const node = _component->TryGetNode();
            if (node == nullptr || node->TryGetScene() == nullptr || node->IsPendingRemoval()) {
                return {};
            }
            return TypedRef::Of(*_component);
        }

        void OnWritten(StringView field) override {
            _component->OnPropertyWritten(field);
        }

    private:
        IntrusivePtr<IComponent> _component;
    };

    /// A scene system as a script holds it: looked up at each access, and nothing once the scene is gone
    class SystemScriptObject final : public IScriptObject {
    public:
        /// @p scene is the runtime's, which outlives the host that holds this
        SystemScriptObject(Scene* const& scene, const TypeInfo& type) : _scene(scene), _type(type) {}

        TypedRef Resolve() override {
            return _scene != nullptr ? _scene->FindScriptObject(_type.Name()) : TypedRef{};
        }

        /// A system has no hook that a write by reflection would have to call
        void OnWritten(StringView /*field*/) override {}

    private:
        Scene* const& _scene;
        const TypeInfo& _type;
    };

    /// Marks whose code runs while a hook or a handler is called, for what a script may do from it
    class ScriptCallScope {
    public:
        ScriptCallScope(ScriptRuntime& runtime, const ScriptInstance& instance, bool sealed = false) : _runtime(runtime), _outer(std::exchange(runtime._current, &instance)), _sealed(sealed) {
            _runtime._sealed += _sealed ? 1 : 0;
        }

        ~ScriptCallScope() {
            _runtime._sealed -= _sealed ? 1 : 0;
            _runtime._current = _outer;
        }

        ScriptCallScope(const ScriptCallScope&) = delete;
        ScriptCallScope& operator=(const ScriptCallScope&) = delete;

    private:
        ScriptRuntime& _runtime;
        const ScriptInstance* _outer;
        bool _sealed;
    };

    namespace {

        std::unexpected<ScriptError> InstanceGone() {
            return std::unexpected(ScriptError{ScriptStatus::stale_handle, String("the script instance has ended")});
        }

        /// The handler of one subscription
        struct EventHandler {
            // First, so destroyed last: a subscription that ends while it runs goes after its instance, and its function still needs the VM
            IntrusivePtr<ScriptRuntime> runtime;
            LuauRef function;
            ScriptInstance* instance = nullptr;

            void operator()(const EventView& event) const {
                instance->GetOwner().Deliver(*instance, function, event);
            }
        };

    }  // namespace

    std::expected<String, String> ReadScriptSource(StringView path) {
        // A path from content: `ResolvePath` alone would take an absolute one
        if (!IsConfinedVirtualPath(path)) {
            return std::unexpected(Format("'{}' is not a virtual path of a script", ShownName(path)));
        }
        const Path file = CoreManager::GetFileSystem().ResolvePath(path);
        if (file.Empty()) {
            return std::unexpected(Format("there is no script file '{}'", path));
        }
        auto source = ReadTextFile(file.View());
        if (!source) {
            return std::unexpected(Format("{}: {}", path, source.error()));
        }
        if (source->size() > kMaxScriptSourceBytes) {
            return std::unexpected(Format("{}: a script file of {} bytes is over the {} a script may have", path, source->size(), kMaxScriptSourceBytes));
        }
        return std::move(*source);
    }

    ScriptClass::ScriptClass(IntrusivePtr<ScriptRuntime> runtime, String path) : _runtime(std::move(runtime)), _path(std::move(path)) {}

    ScriptClass::~ScriptClass() {
        if (const auto found = _runtime->_classes.find(_path); found != _runtime->_classes.end() && found->second == this) {
            _runtime->_classes.erase(found);
        }
    }

    std::expected<bool, String> ScriptClass::HasMethod(ScriptHook hook) const {
        return _runtime->GetVm().HasMethod(_table, EnumUtils<ScriptHook>::ToString(hook));
    }

    ScriptHookProfile& ScriptClass::ProfileOf(ScriptHook hook) {
        ScriptHookProfile*& profile = _hookProfiles[static_cast<size_t>(hook)];
        if (profile == nullptr) {
            profile = &ScriptProfiler::GetInstance().HookOf(_path, EnumUtils<ScriptHook>::ToString(hook));
        }
        return *profile;
    }

    ScriptHookProfile& ScriptClass::ProfileOf(const TypeInfo& event) {
        ScriptHookProfile*& profile = _eventProfiles[&event];
        if (profile == nullptr) {
            profile = &ScriptProfiler::GetInstance().HookOf(_path, event.Name());
        }
        return *profile;
    }

    ScriptHookProfile& ScriptClass::ProfileOf(ScriptMessageRow row) {
        ScriptHookProfile*& profile = _messageProfiles[static_cast<size_t>(row)];
        if (profile == nullptr) {
            profile = &ScriptProfiler::GetInstance().HookOf(_path, EnumUtils<ScriptMessageRow>::ToString(row));
        }
        return *profile;
    }

    void ScriptClass::AddUser(ScriptComponent& user) {
        _users.push_back(&user);
    }

    void ScriptClass::RemoveUser(ScriptComponent& user) {
        _users.erase(eastl::remove(_users.begin(), _users.end(), &user), _users.end());
    }

    ScriptInstance::ScriptInstance(IntrusivePtr<ScriptRuntime> runtime, ScriptComponent& owner, IntrusivePtr<ScriptClass> scriptClass, LuauRef self, uint32_t id)
        : _runtime(std::move(runtime)), _class(std::move(scriptClass)), _self(std::move(self)), _owner(owner), _id(id) {
        _runtime->_instances[_id] = this;
    }

    ScriptInstance::~ScriptInstance() {
        // A listener left in the messages would point here
        Close();
        _runtime->_instances.erase(_id);
    }

    std::expected<void, String> ScriptInstance::SetMember(StringView name, const ScriptValue& value) {
        return _runtime->GetVm().SetMember(_self, name, value);
    }

    std::expected<void, String> ScriptInstance::SetNodeMember(StringView name, SceneNode* node) {
        const Optional<uint64_t> id = node != nullptr ? Optional<uint64_t>(_runtime->HandOut(*node)) : std::nullopt;
        return _runtime->GetVm().SetNodeMember(_self, name, id);
    }

    std::expected<void, String> ScriptInstance::SetNodeListMember(StringView name, const Vector<SceneNode*>& nodes) {
        Vector<uint64_t> ids;
        ids.reserve(nodes.size());
        for (SceneNode* const node : nodes) {
            ids.push_back(_runtime->HandOut(*node));
        }
        return _runtime->GetVm().SetNodeListMember(_self, name, ids);
    }

    std::expected<bool, String> ScriptInstance::HasMethod(ScriptHook hook, bool sealed) {
        // The lookup runs an `__index` of the class, which may edit the tree no more than the hook's call may
        const ScriptCallScope running(*_runtime, *this, sealed || hook == ScriptHook::stop);
        return _runtime->GetVm().HasMethod(_self, EnumUtils<ScriptHook>::ToString(hook));
    }

    std::expected<void, String> ScriptInstance::Call(ScriptHook hook) {
        const ScriptHookScope scope(_class->ProfileOf(hook));
        const ScriptCallScope running(*_runtime, *this, hook == ScriptHook::stop);
        return _runtime->GetVm().CallMethod(_self, EnumUtils<ScriptHook>::ToString(hook), _runtime->AllowanceOf(hook));
    }

    std::expected<void, String> ScriptInstance::Call(ScriptHook hook, double argument) {
        const ScriptHookScope scope(_class->ProfileOf(hook));
        const ScriptCallScope running(*_runtime, *this);
        return _runtime->GetVm().CallMethod(_self, EnumUtils<ScriptHook>::ToString(hook), argument);
    }

    std::expected<void, String> ScriptInstance::Call(ScriptHook hook, const LuauRef& argument) {
        const ScriptHookScope scope(_class->ProfileOf(hook));
        const ScriptCallScope running(*_runtime, *this);
        return _runtime->GetVm().CallMethod(_self, EnumUtils<ScriptHook>::ToString(hook), argument, _runtime->AllowanceOf(hook));
    }

    std::expected<LuauRef, String> ScriptInstance::CallForValue(ScriptHook hook, bool sealed) {
        const ScriptHookScope scope(_class->ProfileOf(hook));
        const ScriptCallScope running(*_runtime, *this, sealed);
        return _runtime->GetVm().CallForValue(_self, EnumUtils<ScriptHook>::ToString(hook), _runtime->AllowanceOf(hook));
    }

    std::expected<void, String> ScriptInstance::CallWithEvent(const LuauRef& function, const EventView& event) {
        const ScriptHookScope scope(_class->ProfileOf(event.Type()));
        const ScriptCallScope running(*_runtime, *this);
        return _runtime->GetVm().CallWithEvent(function, _self, event);
    }

    std::expected<void, String> ScriptInstance::CallListener(const LuauRef& function, LuauArguments arguments) {
        const ScriptHookScope scope(_class->ProfileOf(ScriptMessageRow::listen));
        const ScriptCallScope running(*_runtime, *this);
        return _runtime->GetVm().CallWithArguments(function, _self, arguments);
    }

    std::expected<bool, String> ScriptInstance::HasFunction(StringView name) {
        return _runtime->GetVm().HasMethod(_self, name);
    }

    std::expected<int, String> ScriptInstance::CallForAll(StringView method, LuauArguments arguments) {
        const ScriptHookScope scope(_class->ProfileOf(ScriptMessageRow::call));
        const ScriptCallScope running(*_runtime, *this);
        return _runtime->GetVm().CallForAll(_self, method, arguments);
    }

    bool ScriptInstance::IsFrameSpent() {
        return _runtime->IsFrameSpent();
    }

    bool ScriptInstance::RanOutOfMemory() const {
        return _runtime->GetVm().GetTrippedLimit() == LuauLimit::Memory;
    }

    std::expected<void, ScriptError> ScriptInstance::CheckMaySubscribe() const {
        if (_closed) {
            return InstanceGone();
        }
        if (_events.Count() + _listening.size() >= kMaxSubscriptionsPerInstance) {
            return std::unexpected(ScriptError{ScriptStatus::limit_exceeded, Format("an instance holds at most {} subscriptions: subscribe once, in start", kMaxSubscriptionsPerInstance)});
        }
        return {};
    }

    std::expected<void, ScriptError> ScriptInstance::Listen(StringView name, LuauRef handler) {
        if (auto may = CheckMaySubscribe(); !may) {
            return may;
        }
        _listening.push_back(_runtime->_messages.Listen(*this, name, std::move(handler)));
        return {};
    }

    std::expected<void, ScriptError> ScriptInstance::Subscribe(Optional<ScriptHandle> object, StringView event, LuauRef handler) {
        if (auto may = CheckMaySubscribe(); !may) {
            return may;
        }
        EventHandler deliver{_runtime, std::move(handler), this};
        ScriptHost& host = _runtime->_host;
        if (object) {
            return host.Subscribe(*object, event, _events, std::move(deliver));
        }
        if (auto subscribed = _events.Subscribe(event, std::move(deliver), host.Registry()); !subscribed) {
            return std::unexpected(ScriptError{ScriptStatusOf(subscribed.error().status), std::move(subscribed.error().message)});
        }
        return {};
    }

    void ScriptInstance::Close() {
        _closed = true;
        _events.UnsubscribeAll();
        for (const IntrusivePtr<ScriptListener>& listener : _listening) {
            _runtime->_messages.Drop(*listener);
        }
        _listening.clear();
    }

    ScriptRuntime::ScriptRuntime(Scene& scene) : _scene(&scene), _host(CoreManager::GetControlService().Roots()), _vm(_host, this) {
        _host.SetLinks(this);
    }

    ScriptRuntime::~ScriptRuntime() = default;

    bool ScriptRuntime::IsFrameSpent() {
        // What a script sends or calls from the `start` of a load arrives whatever the frame has spent
        if (_loading != 0 || !_vm.IsFrameBudgetSpent()) {
            return false;
        }
        if (const uint64_t frame = FrameArena::GetFrameNumber(); frame != _warnedFrame) {
            _warnedFrame = frame;
            LOG_WARNING("The scripts of this frame have spent their budget: the other calls wait for the next frame, and their events are lost");
        }
        return true;
    }

    std::expected<IntrusivePtr<ScriptInstance>, String> ScriptRuntime::CreateInstance(ScriptComponent& owner, IntrusivePtr<ScriptClass> scriptClass) {
        const uint32_t id = ++_lastInstance;
        auto self = _vm.NewInstance(scriptClass->GetTable(), id);
        if (!self) {
            return std::unexpected(std::move(self.error()));
        }
        return New<ScriptInstance>(IntrusivePtr<ScriptRuntime>(this), owner, std::move(scriptClass), std::move(*self), id);
    }

    IntrusivePtr<ScriptClass> ScriptRuntime::GetClass(StringView path) {
        String key(path);
        IntrusivePtr<ScriptClass> scriptClass;
        if (const auto found = _classes.find(key); found != _classes.end()) {
            scriptClass = IntrusivePtr<ScriptClass>(found->second);
        } else {
            scriptClass = New<ScriptClass>(IntrusivePtr<ScriptRuntime>(this), key);
            _classes[std::move(key)] = scriptClass.Get();
            // The handle is a member of the class, so the pointer lives as long as the watch does
            scriptClass->_watch = CoreManager::GetFileWatcher().WatchFile(
                path,
                [watched = scriptClass.Get()](FileChange& change) {
                    // The chunk may remove the last component that holds the class
                    const IntrusivePtr<ScriptClass> held(watched);
                    held->GetRuntime().Reload(*held);
                    if (!held->GetReadError().empty()) {
                        change.ok = false;
                        change.error = held->GetReadError();
                    }
                },
                kWatchConsumer);
        }
        if (!scriptClass->IsLoaded()) {
            Read(*scriptClass);
        }
        return scriptClass;
    }

    ScriptReadResult ScriptRuntime::Reload(ScriptClass& scriptClass) {
        const ScriptReadResult result = Read(scriptClass);
        if (result == ScriptReadResult::Refused) {
            LOG_ERROR("Script '{}' is not reloaded: {}", scriptClass.GetPath(), scriptClass.GetReadError());
        } else if (result == ScriptReadResult::Missing) {
            LOG_WARNING("Script '{}' is not reloaded: {}", scriptClass.GetPath(), scriptClass.GetReadError());
        }
        return result;
    }

    ScriptReadResult ScriptRuntime::Read(ScriptClass& scriptClass) {
        // The instances made of what is read here take the declarations of the same text, watched or not
        ScriptDeclarations::GetInstance().Refresh(StringView(scriptClass._path));
        ScriptReadResult result = ScriptReadResult::Unchanged;
        String error;
        if (auto source = ReadScriptSource(scriptClass._path); !source) {
            result = ScriptReadResult::Missing;
            error = std::move(source.error());
        } else if (!scriptClass._table || *source != scriptClass._source) {
            // The new chunk runs before anything of the old code is given up
            if (auto table = _vm.LoadClass(scriptClass._path, *source); !table) {
                result = ScriptReadResult::Refused;
                error = std::move(table.error());
            } else {
                result = ScriptReadResult::Swapped;
                scriptClass._table = std::move(*table);
                scriptClass._source = std::move(*source);
                ++scriptClass._version;
            }
        }
        if (result == ScriptReadResult::Swapped || error != scriptClass._readError) {
            scriptClass._readError = std::move(error);
            for (ScriptComponent* const user : scriptClass._users) {
                user->OnScriptRead();
            }
        }
        return result;
    }

    void ScriptRuntime::CollectClasses(Vector<IntrusivePtr<ScriptClass>>& out, Optional<StringView> path) const {
        for (const auto& [classPath, scriptClass] : _classes) {
            if (!path || StringView(classPath) == *path) {
                out.push_back(IntrusivePtr<ScriptClass>(scriptClass));
            }
        }
    }

    void ScriptRuntime::ReleaseHandles() {
        _scene = nullptr;
        _elements.Clear();
        _nodes.Clear();
        _spawner.Clear();
        for (const auto& [type, handle] : _systemHandles) {
            (void)_host.Detach(handle);
        }
        _systemHandles.clear();
        // Taken out first: a component that dies here finds no entry of its own
        const auto followed = std::exchange(_followed, {});
        for (const auto& [component, entry] : followed) {
            (void)_host.Detach(entry.handle);
        }
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptRuntime::FindComponent(uint32_t instance, Optional<StringView> path, StringView type, Optional<StringView> script) {
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        SceneNode* node = found->second->GetOwner().TryGetNode();
        Scene* const scene = node != nullptr ? node->TryGetScene() : nullptr;
        if (scene == nullptr) {
            return Optional<ScriptHandle>{};
        }
        if (path) {
            const auto at = FindSceneNodeByPath(scene->GetRootNode(), *path, _segment);
            if (!at) {
                return std::unexpected(ScriptError{ScriptStatus::invalid_path, Format("path '{}': {}", ShownName(*path), at.error())});
            }
            node = *at;
        }
        if (node == nullptr || node->IsPendingRemoval()) {
            return Optional<ScriptHandle>{};
        }
        // Its own, which need not be the first script of its node
        if (!path && !script && type == ScriptComponent::GetStaticTypeName()) {
            auto own = HandleOf(found->second->GetOwner());
            if (!own) {
                return std::unexpected(std::move(own.error()));
            }
            return Optional<ScriptHandle>(*own);
        }
        return ComponentOf(*node, type, script);
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptRuntime::FindSceneSystem(uint32_t instance, StringView name) {
        if (_instances.find(instance) == _instances.end()) {
            return InstanceGone();
        }
        const TypedRef object = _scene != nullptr ? _scene->FindScriptObject(name) : TypedRef{};
        if (!object) {
            return Optional<ScriptHandle>{};
        }
        if (const auto found = _systemHandles.find(object.type); found != _systemHandles.end()) {
            return Optional<ScriptHandle>(found->second);
        }
        const auto handle = _host.Follow(New<SystemScriptObject>(_scene, *object.type), true);
        if (!handle) {
            return std::unexpected(handle.error());
        }
        _systemHandles[object.type] = *handle;
        return Optional<ScriptHandle>(*handle);
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptRuntime::ComponentOf(SceneNode& node, StringView type, Optional<StringView> script) {
        if (script && type != ScriptComponent::GetStaticTypeName()) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, Format("a script file picks a {} only", ScriptComponent::GetStaticTypeName())});
        }
        const IntrusivePtr<IComponent> component = script ? IntrusivePtr<IComponent>(ScriptOf(node, *script)) : node.GetComponent(type);
        if (!component) {
            return Optional<ScriptHandle>{};
        }
        auto handle = HandleOf(*component);
        if (!handle) {
            return std::unexpected(std::move(handle.error()));
        }
        return Optional<ScriptHandle>(*handle);
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptRuntime::ElementOf(SceneNode& node, StringView name) {
        return _elements.Find(node, name);
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptRuntime::ElementComponent(ScriptHandle element, StringView type) {
        return _elements.ComponentOf(element, type);
    }

    std::expected<Optional<uint64_t>, ScriptError> ScriptRuntime::FindNode(uint32_t instance, Optional<StringView> path) {
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        SceneNode* const node = found->second->GetOwner().TryGetNode();
        Scene* const scene = node != nullptr ? node->TryGetScene() : nullptr;
        if (scene == nullptr) {
            return Optional<uint64_t>{};
        }
        return path ? FindBelow(scene->GetRootNode(), *path) : FindBelow(*node, {});
    }

    std::expected<SceneNode*, ScriptError> ScriptRuntime::NodeAt(SceneNode& from, StringView path) {
        SceneNode* node = &from;
        if (!path.empty()) {
            const auto at = FindSceneNodeByPath(from, path, _segment);
            if (!at) {
                return std::unexpected(ScriptError{ScriptStatus::invalid_path, Format("path '{}': {}", ShownName(path), at.error())});
            }
            node = *at;
        }
        return node != nullptr && !node->IsPendingRemoval() ? node : nullptr;
    }

    std::expected<Optional<uint64_t>, ScriptError> ScriptRuntime::FindBelow(SceneNode& from, StringView path) {
        const auto node = NodeAt(from, path);
        if (!node) {
            return std::unexpected(node.error());
        }
        if (*node == nullptr) {
            return Optional<uint64_t>{};
        }
        return Optional<uint64_t>(_nodes.HandOut(**node));
    }

    uint64_t ScriptRuntime::HandOut(SceneNode& node) {
        return _nodes.HandOut(node);
    }

    void ScriptRuntime::HandOutById(uint64_t node) {
        // The walk of the tree is for a node no value was made of yet, and for one that left it
        if (_nodes.Resolve(node) != nullptr || _scene == nullptr) {
            return;
        }
        if (SceneNode* const named = FindNodeByRuntimeId(_scene->GetRootNode(), node)) {
            (void)_nodes.HandOut(*named);
        }
    }

    SceneNode* ScriptRuntime::ResolveNode(uint64_t node) {
        return _nodes.Resolve(node);
    }

    SceneNode* ScriptRuntime::FindNode(NodeId id) {
        SceneNode* const node = _nodes.Resolve(id.value);
        return node != nullptr && node->TryGetScene() == _scene ? node : nullptr;
    }

    Optional<NodeId> ScriptRuntime::HandOutNode(SceneNode& node) {
        if (_scene == nullptr || node.TryGetScene() != _scene || node.IsPendingRemoval()) {
            return std::nullopt;
        }
        return NodeId{_nodes.HandOut(node)};
    }

    Optional<ScriptHandle> ScriptRuntime::HandOutComponent(IComponent& component) {
        const SceneNode* const node = component.TryGetNode();
        if (_scene == nullptr || node == nullptr || node->TryGetScene() != _scene || node->IsPendingRemoval()) {
            return std::nullopt;
        }
        const auto handle = HandleOf(component);
        return handle ? Optional<ScriptHandle>(*handle) : std::nullopt;
    }

    LuauAllowance ScriptRuntime::AllowanceOf(ScriptHook hook) const {
        const bool cannotWait = hook == ScriptHook::stop || hook == ScriptHook::save || hook == ScriptHook::restore || _loading != 0;
        return cannotWait ? LuauAllowance::Call : LuauAllowance::Frame;
    }

    std::expected<void, ScriptError> ScriptRuntime::CheckMayEditTree() const {
        if (_sealed != 0) {
            return std::unexpected(ScriptError{ScriptStatus::not_callable, String("a script cannot edit the scene tree while a `stop` hook runs, or a `save` that a state dump calls")});
        }
        if (_current != nullptr && _current->_closed) {
            return std::unexpected(ScriptError{ScriptStatus::not_callable, String("the script instance has ended: it edits the scene tree no more")});
        }
        return {};
    }

    std::expected<int, ScriptError> ScriptRuntime::CallScript(uint64_t node, Optional<StringView> script, StringView method, LuauArguments arguments) {
        // Names are taken now, where they can be: the method may remove either node. A PoolString's text stays
        const ScriptInstance* const caller = _current;
        const StringView callerNode = caller != nullptr ? NameOf(caller->GetOwner().TryGetNode()) : StringView();
        const StringView targetNode = NameOf(_nodes.Held(node));
        SceneNode* const target = _nodes.Resolve(node);

        // A start may add and remove components, so they are taken before the first one
        const size_t first = _called.size();
        if (target != nullptr) {
            for (const IntrusivePtr<IComponent>& component : target->GetComponents()) {
                ScriptComponent* const found = AsScript(*component);
                if (found != nullptr && (!script || StringView(found->_script) == *script)) {
                    _called.push_back(IntrusivePtr<ScriptComponent>(found));
                    if (script) {
                        break;
                    }
                }
            }
        }
        const size_t end = _called.size();

        // No message is made before a refusal: it would allocate on every call
        std::expected<int, ScriptError> called;
        // The script whose answer `called` is; none when no one of several is to blame
        IntrusivePtr<ScriptComponent> answering;
        if (first != end) {
            const bool only = end - first == 1;
            // Empty while no script asked has the function
            std::expected<Optional<int>, ScriptError> answer = Optional<int>{};
            IntrusivePtr<ScriptComponent> failed;
            for (size_t i = first; i < end; ++i) {
                // A copy: a call inside this one grows the list
                const IntrusivePtr<ScriptComponent> component = _called[i];
                // The start of an earlier one may have removed it, or the node; one of several that names no file has nothing to be asked
                if (component->TryGetScene() == nullptr || (i != first && component->TryGetNode()->IsPendingRemoval()) || (!only && component->_script.empty())) {
                    continue;
                }
                auto next = component->CallFromScript(method, arguments);
                if (only || (next ? next->has_value() : next.error().code == ScriptStatus::script_error)) {
                    answer = std::move(next);
                    answering = component;
                    break;
                }
                if (!next && !failed) {
                    answer = std::move(next);
                    failed = component;
                }
                // A tripped limit is sticky: it would fail the start of every later one
                if (_vm.GetTrippedLimit() != LuauLimit::None) {
                    break;
                }
            }
            _called.erase(_called.begin() + static_cast<ptrdiff_t>(first), _called.end());
            if (!answering) {
                answering = failed;
            }
            if (!answer) {
                called = std::unexpected(std::move(answer.error()));
            } else if (*answer) {
                called = **answer;
            } else {
                called = std::unexpected(ScriptError{ScriptStatus::unknown_method, String(answering ? "the script has no such function" : "no script of the node has such a function")});
            }
        } else if (target == nullptr) {
            called = std::unexpected(ScriptError{ScriptStatus::stale_handle, String("the node has been removed")});
        } else if (script) {
            called = std::unexpected(ScriptError{ScriptStatus::not_found, Format("the node has no script '{}'", ShownName(*script))});
        } else {
            called = std::unexpected(ScriptError{ScriptStatus::not_found, String("the node has no ScriptComponent")});
        }
        if (!called) {
            const String to = answering && !answering->_script.empty() ? Format("script '{}' of node '{}'", answering->_script, targetNode) : Format("node '{}'", targetNode);
            const String from = caller != nullptr ? Format("script '{}' of node '{}'", caller->GetPath(), callerNode) : String("a script chunk");
            called.error().message = Format("method '{}' of {}, called by {}: {}", ShownName(method), to, from, Shortened(called.error().message));
        }
        return called;
    }

    std::expected<void, ScriptError> ScriptRuntime::RemoveNode(uint64_t node) {
        if (const auto may = CheckMayEditTree(); !may) {
            return may;
        }
        SceneNode* const target = _nodes.Resolve(node);
        if (target == nullptr) {
            return {};  // removed already, by this script or by anyone
        }
        Scene& scene = *target->TryGetScene();
        if (target == &scene.GetRootNode()) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, String("the root of the scene cannot be removed")});
        }
        scene.RemoveNodeLater(*target);
        return {};
    }

    std::expected<Scene*, ScriptError> ScriptRuntime::BeginSpawn(uint32_t instance, Optional<StringView> name) {
        if (auto may = CheckMayEditTree(); !may) {
            return std::unexpected(std::move(may.error()));
        }
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        const SceneNode* const node = found->second->GetOwner().TryGetNode();
        Scene* const scene = node != nullptr ? node->TryGetScene() : nullptr;
        if (scene == nullptr) {
            return std::unexpected(ScriptError{ScriptStatus::stale_handle, String("the script is in no scene")});
        }
        if (name && (name->empty() || name->size() > SceneNode::kMaxNameBytes || name->find('\0') != StringView::npos)) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, Format("the name of a node is a text of 1 to {} bytes without a zero byte", SceneNode::kMaxNameBytes)});
        }
        const uint32_t calls = _vm.GetLimits().frameSpawns;
        if (_loading == 0 && !_spawner.TakeCall(calls)) {
            return std::unexpected(ScriptError{ScriptStatus::limit_exceeded, Format("at most {} spawn and clone calls in one frame", calls)});
        }
        return scene;
    }

    std::expected<SceneNode*, ScriptError> ScriptRuntime::NodeNamed(Scene& scene, const ScriptNodeRef& node, StringView what) {
        if (const uint64_t* id = std::get_if<uint64_t>(&node)) {
            SceneNode* const named = _nodes.Resolve(*id);
            if (named == nullptr || named->TryGetScene() != &scene) {
                return std::unexpected(ScriptError{ScriptStatus::stale_handle, Format("the {} node has been removed", what)});
            }
            return named;
        }
        const StringView path = std::get<StringView>(node);
        auto named = NodeAt(scene.GetRootNode(), path);
        if (named && *named == nullptr) {
            return std::unexpected(ScriptError{ScriptStatus::not_found, Format("there is no {} node at '{}'", what, ShownName(path))});
        }
        return named;
    }

    std::expected<void, ScriptError> ScriptRuntime::CheckRoom(Scene& scene, size_t nodes) {
        const size_t limit = _vm.GetLimits().spawnedNodes;
        if (!_spawner.HasRoom(scene.GetRootNode(), nodes, limit)) {
            return std::unexpected(ScriptError{ScriptStatus::limit_exceeded, Format("at most {} spawned nodes are in a scene at once: remove some first, or reuse hidden ones", limit)});
        }
        return {};
    }

    std::expected<uint64_t, ScriptError> ScriptRuntime::SpawnNode(uint32_t instance, StringView file, const ScriptNodeRef& parent, Optional<StringView> name) {
        const auto scene = BeginSpawn(instance, name);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        const auto target = NodeNamed(**scene, parent, "parent");
        if (!target) {
            return std::unexpected(target.error());
        }
        if (!IsValidNodeRef(file)) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, Format("'{}' is not the reference of a node file, such as nodes/Bullet", ShownName(file))});
        }
        auto node = _spawner.Read(file, (*scene)->GetName());
        if (!node) {
            return std::unexpected(ScriptError{ScriptStatus::not_found, Format("cannot spawn '{}': {}", file, node.error())});
        }
        if (auto room = CheckRoom(**scene, ScriptSpawner::CountNodes(**node)); !room) {
            return std::unexpected(std::move(room.error()));
        }
        if (name) {
            const auto interned = _host.InternName(*name);
            if (!interned) {
                return std::unexpected(interned.error());
            }
            (*node)->SetName(*interned);
        }
        if (!(*scene)->InsertNode(*node, *target)) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, Format("'{}' cannot be put there", file)});
        }
        _spawner.Count(**node);
        return _nodes.HandOut(**node);
    }

    std::expected<uint64_t, ScriptError> ScriptRuntime::CloneNode(uint32_t instance, const ScriptNodeRef& source, const ScriptNodeRef& parent, Optional<StringView> name) {
        const auto scene = BeginSpawn(instance, name);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        const auto original = NodeNamed(**scene, source, "source");
        if (!original) {
            return std::unexpected(original.error());
        }
        if (*original == &(*scene)->GetRootNode()) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, String("the root of the scene cannot be cloned")});
        }
        const auto target = NodeNamed(**scene, parent, "parent");
        if (!target) {
            return std::unexpected(target.error());
        }
        if (auto room = CheckRoom(**scene, ScriptSpawner::CountCopied(**original)); !room) {
            return std::unexpected(std::move(room.error()));
        }
        PoolString given;
        if (name) {
            const auto interned = _host.InternName(*name);
            if (!interned) {
                return std::unexpected(interned.error());
            }
            given = *interned;
        }
        // The ids and references of the copy are texts a script makes the pool hold, so they are under the budget of its names
        Optional<ScriptError> refused;
        const auto intern = [this, &refused](StringView text) -> Optional<PoolString> {
            auto interned = _host.InternName(text);
            if (!interned) {
                refused = std::move(interned.error());
                return {};
            }
            return *interned;
        };
        const IntrusivePtr<SceneNode> copy = (*scene)->CopyNode(**original, **target, Scene::kAppend, given, intern);
        if (refused) {
            return std::unexpected(std::move(*refused));
        }
        if (!copy) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, String("the node cannot be cloned there")});
        }
        _spawner.Count(*copy);
        return _nodes.HandOut(*copy);
    }

    std::expected<void, ScriptError> ScriptRuntime::Subscribe(uint32_t instance, Optional<ScriptHandle> object, StringView event, LuauRef handler) {
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        return found->second->Subscribe(object, event, std::move(handler));
    }

    std::expected<void, ScriptError> ScriptRuntime::Listen(uint32_t instance, StringView name, LuauRef handler) {
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        return found->second->Listen(name, std::move(handler));
    }

    std::expected<void, ScriptError> ScriptRuntime::Emit(uint32_t instance, StringView name, LuauArguments arguments) {
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        // Held, and its node's name taken now: a listener may remove the sender
        const IntrusivePtr<ScriptInstance> sender(found->second);
        const SceneNode* const node = sender->GetOwner().TryGetNode();
        const ScriptMessage message{name, sender->GetPath(), node != nullptr ? node->GetName() : PoolString(), arguments};
        _messages.Deliver(name, [this, &message](const ScriptListener& listener) {
            // A tripped limit is sticky: every later listener would be stopped for it
            if (_vm.GetTrippedLimit() != LuauLimit::None) {
                return false;
            }
            listener.instance->GetOwner().Hear(*listener.instance, listener.function, message);
            return true;
        });
        return {};
    }

    std::expected<ScriptHandle, ScriptError> ScriptRuntime::HandleOf(IComponent& component) {
        // The entry holds the component, so its address names no other while the entry lives
        if (const auto found = _followed.find(&component); found != _followed.end()) {
            return found->second.handle;
        }
        if (_followed.size() >= _pruneAt) {
            PruneHandles();
        }
        IntrusivePtr<ComponentScriptObject> object = New<ComponentScriptObject>(component);
        const auto handle = _host.Follow(object, true);
        if (handle) {
            _followed[&component] = Followed{*handle, std::move(object)};
        }
        return handle;
    }

    void ScriptRuntime::PruneHandles() {
        for (auto it = _followed.begin(); it != _followed.end();) {
            if (it->second.object->Resolve()) {
                ++it;
                continue;
            }
            (void)_host.Detach(it->second.handle);
            it = _followed.erase(it);
        }
        _pruneAt = std::max(kMinPruneSize, _followed.size() * 2);
    }

    ScriptSystem::ScriptSystem(Scene& scene) : _runtime(New<ScriptRuntime>(scene)) {}

    ScriptSystem::~ScriptSystem() {
        _runtime->ReleaseHandles();
    }

}  // namespace BECore
