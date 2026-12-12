#include "ScriptComponent.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/ScriptComponent.gen.hpp>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptSystem.h>

namespace BECore {

    namespace {

        constexpr StringView kScriptField = "script";
        constexpr StringView kErrorField = "error";

        constexpr StringView kStart = "start";
        constexpr StringView kUpdate = "update";
        constexpr StringView kFixedUpdate = "fixedUpdate";
        constexpr StringView kStop = "stop";

    }  // namespace

    ScriptComponent::ScriptComponent() = default;
    ScriptComponent::~ScriptComponent() = default;

    void ScriptComponent::OnAttached() {
        _error.clear();
        _failed = false;
        if (GetNode().TryGetScene() != nullptr) {
            SubscribeInScene<SceneEvents::SceneUpdateEvent, &ScriptComponent::OnUpdate>(this);
            SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &ScriptComponent::OnFixedUpdate>(this);
        }
    }

    void ScriptComponent::OnDetached() {
        StopScript();
    }

    void ScriptComponent::OnPropertyWritten(StringView field) {
        // An empty name is the inspector's, which does not say what it changed
        if (field.empty() ? _script == _startedPath : field != kScriptField) {
            return;
        }
        StopScript();
        _error.clear();
        _failed = false;
    }

    void ScriptComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        if (_script.empty()) {
            return;
        }
        const auto source = ReadScriptSource(_script);
        if (!source) {
            problems.Add(ContentSeverity::Error, kScriptField, source.error());
        } else if (const Optional<String> error = LuauVm::CheckSyntax(_script, *source)) {
            problems.Add(ContentSeverity::Error, kScriptField, *error);
        }
    }

    bool ScriptComponent::IsFieldSaved(StringView field) const {
        return field != kErrorField;
    }

    void ScriptComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& event) {
        Tick(kUpdate, &ScriptInstance::hasUpdate, event.deltaTime);
    }

    void ScriptComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        Tick(kFixedUpdate, &ScriptInstance::hasFixedUpdate, event.deltaTime);
    }

    void ScriptComponent::Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event) {
        if (!IsEnabled() || !IsSceneActive()) {
            return;
        }
        // The handler may remove this component or change its script: both live until it returns
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptInstance> held(&instance);
        if (const auto called = instance.CallWithEvent(function, event); !called) {
            Fail(&instance, instance.GetPath(), called.error());
        }
    }

    void ScriptComponent::Tick(StringView method, bool ScriptInstance::* has, float deltaTime) {
        if (_failed) {
            return;
        }
        // A hook may remove this component or change its script: both live until the call returns
        const IntrusivePtr<ScriptComponent> keep(this);
        if (!_instance) {
            Start();
        }
        const IntrusivePtr<ScriptInstance> instance = _instance;
        if (_failed || !instance || !((*instance).*has)) {
            return;
        }
        if (const auto called = instance->Call(method, deltaTime); !called) {
            Fail(instance.Get(), instance->GetPath(), called.error());
        }
    }

    void ScriptComponent::Start() {
        if (_script.empty()) {
            return;
        }
        _startedPath = _script;
        const String path = _script;
        auto created = GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime().CreateInstance(*this, path);
        if (!created) {
            Fail(nullptr, path, created.error());
            return;
        }
        // The chunk has run: it may have removed the component or changed `script`
        if (TryGetScene() == nullptr || _script != path) {
            return;
        }
        const IntrusivePtr<ScriptInstance> instance = std::move(*created);
        _instance = instance;
        if (!CallIfPresent(*instance, kStart) || _instance != instance) {
            return;
        }
        instance->hasUpdate = Has(*instance, kUpdate);
        instance->hasFixedUpdate = !_failed && Has(*instance, kFixedUpdate);
    }

    void ScriptComponent::StopScript() {
        // Taken first: whatever `stop` does finds no instance to call or to stop again
        const IntrusivePtr<ScriptInstance> instance = std::move(_instance);
        if (instance) {
            // Before `stop`: an instance that is leaving hears no event
            instance->Close();
            if (!_failed) {
                CallIfPresent(*instance, kStop);
            }
        }
    }

    bool ScriptComponent::Has(ScriptInstance& instance, StringView method) {
        const auto has = instance.HasMethod(method);
        if (!has) {
            Fail(&instance, instance.GetPath(), has.error());
            return false;
        }
        return *has;
    }

    bool ScriptComponent::CallIfPresent(ScriptInstance& instance, StringView method) {
        const auto has = instance.HasMethod(method);
        std::expected<void, String> called;
        if (!has) {
            called = std::unexpected(has.error());
        } else if (*has) {
            called = instance.Call(method);
        }
        if (!called) {
            Fail(&instance, instance.GetPath(), called.error());
            return false;
        }
        return true;
    }

    void ScriptComponent::Fail(const ScriptInstance* instance, StringView path, StringView message) {
        const SceneNode* const node = TryGetNode();
        LOG_ERROR("Script '{}' of node '{}': {}", path, node != nullptr ? node->GetName().ToStringView() : StringView("<removed>"), message);
        if (instance == _instance.Get() && path == StringView(_script)) {
            _error = String(message);
            _failed = true;
            if (_instance) {
                _instance->Close();
            }
        }
    }

}  // namespace BECore
