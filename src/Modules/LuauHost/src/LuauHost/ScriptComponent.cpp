#include "ScriptComponent.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/ScriptComponent.gen.hpp>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptMessages.h>
#include <LuauHost/ScriptSystem.h>

namespace BECore {

    namespace {

        constexpr StringView kScriptField = "script";
        constexpr StringView kErrorField = "error";
        constexpr StringView kDeclaredField = "declared";
        constexpr StringView kWarningField = "warning";
        constexpr StringView kRandomAttribute = "random";
        constexpr StringView kStateElement = "state";

    }  // namespace

    ScriptComponent::ScriptComponent() = default;
    ScriptComponent::~ScriptComponent() = default;

    void ScriptComponent::Initialize() {
        AttachSchema();
    }

    void ScriptComponent::OnAttached() {
        AttachSchema();
        _error.clear();
        _runError.clear();
        _failed = false;
        if (GetNode().TryGetScene() != nullptr) {
            SubscribeInScene<SceneEvents::SceneUpdateEvent, &ScriptComponent::OnUpdate>(this);
            SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &ScriptComponent::OnFixedUpdate>(this);
        }
    }

    void ScriptComponent::OnDetached() {
        StopScript();
        ReleaseClass();
    }

    void ScriptComponent::OnPropertyWritten(StringView field) {
        // Written only by a load of a state dump, over the error of the instance that runs now
        if (field == kErrorField) {
            ShowError();
            return;
        }
        AttachSchema();
        // An empty name is the inspector's, which does not say what it changed
        if (field.empty() ? _script == _startedPath : field != kScriptField) {
            ApplyFields();
            return;
        }
        StopScript();
        ReleaseClass();
        _error.clear();
        _runError.clear();
        _failed = false;
    }

    void ScriptComponent::SaveRunState(ISerializer& serializer, RunStateNotes& notes) {
        if (_failed) {
            serializer.WriteAttribute(kErrorField, StringView(_runError.data(), _runError.size()));
            notes.CannotSave(Format("the state of '{}'", _script), "it stopped with an error, so a load leaves it stopped and its `self` is lost");
            return;
        }
        // Held: `save` may remove this component or change its script
        const IntrusivePtr<ScriptInstance> instance = _instance;
        if (!instance) {
            return;
        }
        LuauVm& vm = instance->GetRuntime().GetVm();
        // Put back after `save`, which may draw: every script of the scene then keeps one state, and a dump takes nothing from the sequence
        const uint64_t random = vm.GetRandomState();
        serializer.WriteAttribute(kRandomAttribute, random);
        SaveScriptData(*instance, serializer, notes);
        vm.SetRandomState(random);
    }

    void ScriptComponent::SaveScriptData(ScriptInstance& instance, ISerializer& serializer, RunStateNotes& notes) {
        const String what = Format("the state of '{}'", instance.GetPath());
        const auto failed = [&](const String& error) {
            LOG_WARNING("Script '{}': `save` for a state dump failed: {}", instance.GetPath(), error);
            notes.CannotSave(what, Format("`save` failed: {}", error));
        };
        const auto saves = instance.HasMethod(ScriptHook::save, true);
        if (!saves) {
            failed(saves.error());
            return;
        }
        const auto restores = instance.HasMethod(ScriptHook::restore, true);
        if (!restores) {
            failed(restores.error());
            return;
        }
        if (!*saves || !*restores) {
            notes.CannotSave(what, "it has no `save` and `restore`, so a load starts it again from `start`");
            return;
        }
        const auto saved = instance.CallForValue(ScriptHook::save, true);
        if (!saved) {
            failed(saved.error());
            return;
        }
        // `nil` is nothing to keep, as at a reload
        if (!*saved) {
            return;
        }
        const LuauDataRead read = instance.GetRuntime().GetVm().ReadData(*saved, kStateElement);
        if (read.data) {
            WriteLuauData(serializer, kStateElement, *read.data);
        }
        if (!read.losses.empty()) {
            String why = "`save` gave what a dump cannot hold, which is left out";
            for (const String& loss : read.losses) {
                why += "; ";
                why += loss;
            }
            notes.CannotSave(what, std::move(why));
        }
    }

    bool ScriptComponent::ReadRunState(IDeserializer& deserializer) {
        UniquePtr<KeptRun> kept = MakeUnique<KeptRun>();
        String error;
        if (deserializer.ReadAttribute(kErrorField, error)) {
            kept->error = std::move(error);
        } else {
            if (!deserializer.ReadAttribute(kRandomAttribute, kept->random)) {
                return false;
            }
            if (deserializer.HasKey(kStateElement)) {
                kept->state.emplace();
                if (!ReadLuauData(deserializer, kStateElement, *kept->state)) {
                    return false;
                }
            }
        }
        _kept = std::move(kept);
        return true;
    }

    void ScriptComponent::StartRunState(const IComponent& dumped) {
        _restoreDue = false;
        const KeptRun* const kept = static_cast<const ScriptComponent&>(dumped)._kept.get();
        // A script that `node:call` of an earlier one of this load started has run `start` alone
        const bool started = std::exchange(_startedByLoad, false);
        if (kept == nullptr || (_instance && !started) || _script.empty()) {
            return;
        }
        // `start` may remove this component
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptRuntime> runtime(&GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime());
        const ScriptLoadScope loading(*runtime);
        if (kept->error) {
            StopScript();
            if (TryGetScene() == nullptr) {
                return;
            }
            StartStopped(*kept->error);
            return;
        }
        if (!started) {
            Start({});
        }
        // `restore` waits for ApplyRunState(): the nodes the script had spawned are not all there yet
        _restoreDue = _instance && !_failed;
        // After `start`, which may draw: the sequence goes on from the dumped moment
        runtime->GetVm().SetRandomState(kept->random);
    }

    void ScriptComponent::ApplyRunState(const IComponent& dumped) {
        const KeptRun* const kept = static_cast<const ScriptComponent&>(dumped)._kept.get();
        Scene* const scene = TryGetScene();
        if (kept == nullptr || scene == nullptr) {
            return;
        }
        // `restore` may remove this component or the scene
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptRuntime> runtime(&scene->GetOrMakeSystem<ScriptSystem>().GetRuntime());
        runtime->RecountSpawned();
        if (kept->error) {
            return;
        }
        const IntrusivePtr<ScriptInstance> instance = _instance;
        if (std::exchange(_restoreDue, false) && instance && !_failed && kept->state) {
            const ScriptLoadScope loading(*runtime);
            if (auto made = runtime->GetVm().MakeData(*kept->state)) {
                Restore(*instance, *made);
            } else {
                LOG_ERROR("Script '{}': the state of a dump is not restored: {}", _script, made.error());
            }
        }
        // After `restore` and what the load ran since this script started, a handler of an event among it, which may have drawn
        runtime->GetVm().SetRandomState(kept->random);
    }

    void ScriptComponent::StartStopped(const String& error) {
        const String path = _script;
        _startedPath = path;
        const IntrusivePtr<ScriptClass> scriptClass = GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime().GetClass(path);
        // The chunk may have run: it may have removed the component or changed `script`
        if (TryGetScene() == nullptr || _script != path) {
            return;
        }
        UseClass(scriptClass);
        _runError = error;
        _failed = true;
        ShowError();
    }

    void ScriptComponent::OnScriptRead() {
        // With no instance, the error of the last start says nothing about new code
        if (!_instance && _class->GetVersion() != _version) {
            _runError.clear();
        }
        ShowError();
    }

    void ScriptComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        // With no script nothing is declared, so each stored value is unused
        if (_script.empty()) {
            ReportFieldProblems({}, problems);
            return;
        }
        const auto source = ReadScriptSource(_script);
        if (!source) {
            problems.Add(ContentSeverity::Error, kScriptField, source.error());
        } else if (const Optional<String> error = LuauVm::CheckSyntax(_script, *source)) {
            problems.Add(ContentSeverity::Error, kScriptField, *error);
        } else {
            ReportFieldProblems(*source, problems);
        }
    }

    bool ScriptComponent::IsFieldSaved(StringView field) const {
        return field != kErrorField && field != kDeclaredField && field != kWarningField;
    }

    void ScriptComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& event) {
        Tick(ScriptHook::update, &ScriptInstance::hasUpdate, event.deltaTime);
    }

    void ScriptComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        Tick(ScriptHook::fixedUpdate, &ScriptInstance::hasFixedUpdate, event.deltaTime);
    }

    bool ScriptComponent::CanHear(ScriptInstance& instance) const {
        return IsEnabled() && IsSceneActive() && !GetNode().IsPendingRemoval() && !instance.IsFrameSpent();
    }

    void ScriptComponent::Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event) {
        if (!CanHear(instance)) {
            return;
        }
        // The handler may remove this component or change its script: both live until it returns
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptInstance> held(&instance);
        if (const auto called = instance.CallWithEvent(function, event); !called) {
            Fail(&instance, instance.GetPath(), called.error());
        }
    }

    void ScriptComponent::Hear(ScriptInstance& instance, const LuauRef& function, const ScriptMessage& message) {
        if (!CanHear(instance)) {
            return;
        }
        // The listener may remove this component or change its script: both live until it returns
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptInstance> held(&instance);
        if (const auto called = instance.CallListener(function, message.arguments); !called) {
            Fail(&instance, instance.GetPath(), Format("event '{}' of script '{}' of node '{}': {}", ShownName(message.name), message.senderPath, message.senderNode.ToStringView(), called.error()));
        }
    }

    void ScriptComponent::Tick(ScriptHook hook, bool ScriptInstance::* has, float deltaTime) {
        // A hook may remove this component or change its script: both live until the call returns
        const IntrusivePtr<ScriptComponent> keep(this);
        // A node that is being removed runs no more: its `stop` comes when it leaves
        if (GetNode().IsPendingRemoval()) {
            return;
        }
        const bool replaced = _class && _class->GetVersion() != _version;
        // Nothing to call, or a frame with no script budget left: what there is to do waits for the next one
        if ((!replaced && (_failed || _script.empty())) || GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime().IsFrameSpent()) {
            return;
        }
        StartIfNeeded();
        const IntrusivePtr<ScriptInstance> instance = _instance;
        // `start` may have spent the frame's budget or removed the node
        if (_failed || !instance || GetNode().IsPendingRemoval() || !((*instance).*has) || instance->IsFrameSpent()) {
            return;
        }
        if (const auto called = instance->Call(hook, deltaTime); !called) {
            Fail(instance.Get(), instance->GetPath(), called.error());
        }
    }

    std::expected<Optional<int>, ScriptError> ScriptComponent::CallFromScript(StringView method, LuauArguments arguments) {
        const auto refused = [](ScriptStatus code, String reason) { return std::unexpected(ScriptError{code, std::move(reason)}); };
        if (_script.empty()) {
            return refused(ScriptStatus::not_found, String("its ScriptComponent names no script"));
        }
        // The start or the method may remove this component or change its script: both live until the call returns
        const IntrusivePtr<ScriptComponent> keep(this);
        if (!_instance && !_starting) {
            const ScriptRuntime& runtime = GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime();
            if (runtime.IsSealed()) {
                return refused(ScriptStatus::not_callable, String("a script cannot be started while a `stop` hook runs, or a `save` that a state dump calls"));
            }
            _startedByLoad = runtime.IsLoading();
            StartIfNeeded();
        }
        const IntrusivePtr<ScriptInstance> instance = _instance;
        if (_failed) {
            return refused(ScriptStatus::not_callable, String("its script has failed"));
        }
        if (!instance) {
            return refused(ScriptStatus::not_callable, String(_starting ? "its script is being loaded" : "its script did not start"));
        }
        const auto has = instance->HasFunction(method);
        if (!has) {
            return refused(ScriptStatus::script_error, has.error());
        }
        if (!*has) {
            return Optional<int>{};
        }
        auto returned = instance->CallForAll(method, arguments);
        if (!returned) {
            return refused(ScriptStatus::script_error, std::move(returned.error()));
        }
        return Optional<int>(*returned);
    }

    void ScriptComponent::StartIfNeeded() {
        if (_class && _class->GetVersion() != _version) {
            Swap();
            // `save` or `stop` may have removed the component
            if (TryGetScene() == nullptr) {
                return;
            }
        }
        if (!_failed && !_instance) {
            Start({});
        }
    }

    IntrusivePtr<ScriptInstance> ScriptComponent::MakeInstance(const String& path) {
        // Held: the chunk may remove the scene
        const IntrusivePtr<ScriptRuntime> runtime(&GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime());
        IntrusivePtr<ScriptClass> scriptClass = runtime->GetClass(path);
        // The chunk may have run: it may have removed the component or changed `script`
        if (TryGetScene() == nullptr || _script != path) {
            return {};
        }
        UseClass(std::move(scriptClass));
        if (!_class->IsLoaded()) {
            Fail(nullptr, path, _class->GetReadError());
            return {};
        }
        auto created = runtime->CreateInstance(*this, _class);
        if (!created) {
            Fail(nullptr, path, created.error());
            return {};
        }
        // The class's `__index` may have run too
        if (TryGetScene() == nullptr || _script != path) {
            return {};
        }
        return std::move(*created);
    }

    void ScriptComponent::Start(const LuauRef& state) {
        // `save` of a reload may have removed the node
        if (_starting || _script.empty() || GetNode().IsPendingRemoval()) {
            return;
        }
        _startedPath = _script;
        const String path = _script;
        _starting = true;
        const IntrusivePtr<ScriptInstance> instance = MakeInstance(path);
        _starting = false;
        if (!instance) {
            return;
        }
        _instance = instance;
        _applied.clear();
        WarnUnusedValues(path);
        ApplyFields();
        if (_failed || !CallIfPresent(*instance, ScriptHook::start)) {
            return;
        }
        // `start` may have failed the instance by a listener of its own
        if (_failed || _instance != instance) {
            return;
        }
        Restore(*instance, state);
        if (_failed || _instance != instance) {
            return;
        }
        instance->hasUpdate = Has(*instance, ScriptHook::update);
        instance->hasFixedUpdate = !_failed && Has(*instance, ScriptHook::fixedUpdate);
    }

    void ScriptComponent::Restore(ScriptInstance& instance, const LuauRef& state) {
        // The file may have lost its `restore` since a state dump kept the state
        if (!state || !Has(instance, ScriptHook::restore)) {
            return;
        }
        if (const auto restored = instance.Call(ScriptHook::restore, state); !restored) {
            Fail(&instance, instance.GetPath(), restored.error());
        }
    }

    void ScriptComponent::Swap() {
        const ScriptClass* const swapped = _class.Get();
        _version = _class->GetVersion();
        _runError.clear();
        LuauRef state;
        if (const IntrusivePtr<ScriptInstance> old = _instance) {
            state = SaveState(*old);
            // Not there when `save` removed the component, changed `script` or ran out of memory
            if (_instance == old) {
                StopScript();
            }
        }
        // `save` or `stop` may have removed the component or changed `script`
        if (_class.Get() != swapped) {
            return;
        }
        _failed = false;
        ShowError();
        Start(state);
    }

    LuauRef ScriptComponent::SaveState(ScriptInstance& instance) {
        // A lookup may run a class's `__index`, which may remove this component or write `script`: the class is then released and `instance` has left
        const IntrusivePtr<ScriptClass> scriptClass = _class;
        if (!Has(instance, ScriptHook::save) || _instance.Get() != &instance) {
            return {};
        }
        const auto restores = scriptClass->HasMethod(ScriptHook::restore);
        if (!restores) {
            Fail(&instance, instance.GetPath(), restores.error());
            return {};
        }
        if (!*restores || _instance.Get() != &instance) {
            return {};
        }
        auto state = instance.CallForValue(ScriptHook::save);
        if (!state) {
            Fail(&instance, instance.GetPath(), state.error());
            return {};
        }
        return std::move(*state);
    }

    void ScriptComponent::UseClass(IntrusivePtr<ScriptClass> scriptClass) {
        ReleaseClass();
        _class = std::move(scriptClass);
        _class->AddUser(*this);
        _version = _class->GetVersion();
        ShowError();
    }

    void ScriptComponent::ReleaseClass() {
        if (_class) {
            _class->RemoveUser(*this);
            _class.Reset();
        }
    }

    void ScriptComponent::ShowError() {
        _error = _class && !_class->GetReadError().empty() ? _class->GetReadError() : _runError;
    }

    void ScriptComponent::StopScript() {
        _restoreDue = false;
        // Taken first: whatever `stop` does finds no instance to call or to stop again
        const IntrusivePtr<ScriptInstance> instance = std::move(_instance);
        if (instance) {
            // Before `stop`: an instance that is leaving hears no event
            instance->Close();
            if (!_failed) {
                CallIfPresent(*instance, ScriptHook::stop);
            }
        }
    }

    bool ScriptComponent::Has(ScriptInstance& instance, ScriptHook hook) {
        const auto has = instance.HasMethod(hook);
        if (!has) {
            Fail(&instance, instance.GetPath(), has.error());
            return false;
        }
        return *has;
    }

    bool ScriptComponent::CallIfPresent(ScriptInstance& instance, ScriptHook hook) {
        const auto has = instance.HasMethod(hook);
        std::expected<void, String> called;
        if (!has) {
            called = std::unexpected(has.error());
        } else if (*has) {
            called = instance.Call(hook);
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
            _runError = String(message);
            _error = _runError;
            _failed = true;
            if (_instance) {
                _instance->Close();
                // Its `self` may be what filled the VM: dropped, with no `stop` or `save` later, so that it can be collected
                if (_instance->RanOutOfMemory()) {
                    _instance.Reset();
                }
            }
        }
    }

    ScriptComponent* AsScript(IComponent& component) {
        return component.GetTypeMeta().typeName == ScriptComponent::GetStaticTypeName() ? static_cast<ScriptComponent*>(&component) : nullptr;
    }

}  // namespace BECore
