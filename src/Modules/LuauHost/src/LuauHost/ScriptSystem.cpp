#include "ScriptSystem.h"

#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <LuauHost/ScriptComponent.h>

namespace BECore {

    /// A component as a script holds it: there while it is attached to a node of a live tree, and told of what a script writes
    class ComponentScriptObject final : public IScriptObject {
    public:
        explicit ComponentScriptObject(IComponent& component) : _component(&component) {}

        TypedRef Resolve() override {
            const SceneNode* const node = _component->TryGetNode();
            if (node == nullptr || node->TryGetScene() == nullptr) {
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
        return std::move(*source);
    }

    ScriptClass::~ScriptClass() {
        if (const auto found = _runtime._classes.find(_path); found != _runtime._classes.end() && found->second == this) {
            _runtime._classes.erase(found);
        }
    }

    ScriptInstance::ScriptInstance(IntrusivePtr<ScriptRuntime> runtime, ScriptComponent& owner, IntrusivePtr<ScriptClass> scriptClass, LuauRef self, uint32_t id)
        : _runtime(std::move(runtime)), _class(std::move(scriptClass)), _self(std::move(self)), _owner(owner), _id(id) {
        _runtime->_instances[_id] = this;
    }

    ScriptInstance::~ScriptInstance() {
        _runtime->_instances.erase(_id);
    }

    std::expected<bool, String> ScriptInstance::HasMethod(StringView name) {
        return _runtime->GetVm().HasMethod(_self, name);
    }

    std::expected<void, String> ScriptInstance::Call(StringView method) {
        return _runtime->GetVm().CallMethod(_self, method);
    }

    std::expected<void, String> ScriptInstance::Call(StringView method, double argument) {
        return _runtime->GetVm().CallMethod(_self, method, argument);
    }

    std::expected<void, String> ScriptInstance::CallWithEvent(const LuauRef& function, const EventView& event) {
        return _runtime->GetVm().CallWithEvent(function, _self, event);
    }

    std::expected<void, ScriptError> ScriptInstance::Subscribe(Optional<ScriptHandle> object, StringView event, LuauRef handler) {
        if (_closed) {
            return InstanceGone();
        }
        EventHandler deliver{_runtime, std::move(handler), this};
        ScriptHost& host = _runtime->_host;
        if (object) {
            return host.Subscribe(*object, event, _events, std::move(deliver));
        }
        if (auto subscribed = _events.Subscribe(event, std::move(deliver), host.Registry()); !subscribed) {
            return std::unexpected(ScriptError{EnumUtils<ScriptStatus>::FromString(EnumUtils<EventByNameStatus>::ToString(subscribed.error().status)), std::move(subscribed.error().message)});
        }
        return {};
    }

    void ScriptInstance::Close() {
        _closed = true;
        _events.UnsubscribeAll();
    }

    ScriptRuntime::ScriptRuntime() : _host(CoreManager::GetControlService().Roots()), _vm(_host, this) {}

    ScriptRuntime::~ScriptRuntime() = default;

    std::expected<IntrusivePtr<ScriptInstance>, String> ScriptRuntime::CreateInstance(ScriptComponent& owner, StringView path) {
        auto scriptClass = LoadClassAt(path);
        if (!scriptClass) {
            return std::unexpected(std::move(scriptClass.error()));
        }
        const uint32_t id = ++_lastInstance;
        auto self = _vm.NewInstance((*scriptClass)->GetTable(), id);
        if (!self) {
            return std::unexpected(std::move(self.error()));
        }
        return New<ScriptInstance>(IntrusivePtr<ScriptRuntime>(this), owner, std::move(*scriptClass), std::move(*self), id);
    }

    std::expected<IntrusivePtr<ScriptClass>, String> ScriptRuntime::LoadClassAt(StringView path) {
        String key(path);
        if (const auto found = _classes.find(key); found != _classes.end()) {
            return IntrusivePtr<ScriptClass>(found->second);
        }
        const auto source = ReadScriptSource(path);
        if (!source) {
            return std::unexpected(source.error());
        }
        auto table = _vm.LoadClass(path, *source);
        if (!table) {
            return std::unexpected(std::move(table.error()));
        }
        IntrusivePtr<ScriptClass> scriptClass = New<ScriptClass>(*this, key, std::move(*table));
        _classes[std::move(key)] = scriptClass.Get();
        return scriptClass;
    }

    void ScriptRuntime::ReleaseHandles() {
        // Taken out first: a component that dies here finds no entry of its own
        const auto followed = std::exchange(_followed, {});
        for (const auto& [component, entry] : followed) {
            (void)_host.Detach(entry.handle);
        }
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptRuntime::FindComponent(uint32_t instance, Optional<StringView> path, StringView type) {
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
        const IntrusivePtr<IComponent> component = node != nullptr ? node->GetComponent(type) : IntrusivePtr<IComponent>{};
        if (!component) {
            return Optional<ScriptHandle>{};
        }
        auto handle = HandleOf(*component);
        if (!handle) {
            return std::unexpected(std::move(handle.error()));
        }
        return Optional<ScriptHandle>(*handle);
    }

    std::expected<void, ScriptError> ScriptRuntime::Subscribe(uint32_t instance, Optional<ScriptHandle> object, StringView event, LuauRef handler) {
        const auto found = _instances.find(instance);
        if (found == _instances.end()) {
            return InstanceGone();
        }
        return found->second->Subscribe(object, event, std::move(handler));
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

    ScriptSystem::ScriptSystem(Scene& /*scene*/) : _runtime(New<ScriptRuntime>()) {}

    ScriptSystem::~ScriptSystem() {
        _runtime->ReleaseHandles();
    }

}  // namespace BECore
