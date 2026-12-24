#include "ScriptComponent.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/RunStateNotes.h>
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
        constexpr StringView kRandomAttribute = "random";
        constexpr StringView kStateElement = "state";

    }  // namespace

    ScriptComponent::ScriptComponent() = default;
    ScriptComponent::~ScriptComponent() = default;

    void ScriptComponent::OnAttached() {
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
        // An empty name is the inspector's, which does not say what it changed
        if (field.empty() ? _script == _startedPath : field != kScriptField) {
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
        const auto saves = instance.HasMethod(ScriptHook::save);
        if (!saves) {
            failed(saves.error());
            return;
        }
        const auto restores = instance.HasMethod(ScriptHook::restore);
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
        const KeptRun* const kept = static_cast<const ScriptComponent&>(dumped)._kept.get();
        if (kept == nullptr || _instance || _script.empty()) {
            return;
        }
        // `start` may remove this component
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptRuntime> runtime(&GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime());
        const ScriptLoadScope loading(*runtime);
        if (kept->error) {
            StartStopped(*kept->error);
            return;
        }
        LuauRef state;
        if (kept->state) {
            if (auto made = runtime->GetVm().MakeData(*kept->state)) {
                state = std::move(*made);
            } else {
                LOG_ERROR("Script '{}': the state of a dump is not restored: {}", _script, made.error());
            }
        }
        Start(state);
        // After `start` and `restore`, which may draw: the sequence goes on from the dumped moment
        runtime->GetVm().SetRandomState(kept->random);
    }

    void ScriptComponent::ApplyRunState(const IComponent& dumped) {
        const KeptRun* const kept = static_cast<const ScriptComponent&>(dumped)._kept.get();
        Scene* const scene = TryGetScene();
        // Once more: what the load ran since this script started, a handler of an event among it, may have drawn
        if (kept != nullptr && !kept->error && scene != nullptr) {
            scene->GetOrMakeSystem<ScriptSystem>().GetRuntime().GetVm().SetRandomState(kept->random);
        }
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
        Tick(ScriptHook::update, &ScriptInstance::hasUpdate, event.deltaTime);
    }

    void ScriptComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        Tick(ScriptHook::fixedUpdate, &ScriptInstance::hasFixedUpdate, event.deltaTime);
    }

    void ScriptComponent::Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event) {
        if (!IsEnabled() || !IsSceneActive() || GetNode().IsPendingRemoval() || instance.IsFrameSpent()) {
            return;
        }
        // The handler may remove this component or change its script: both live until it returns
        const IntrusivePtr<ScriptComponent> keep(this);
        const IntrusivePtr<ScriptInstance> held(&instance);
        if (const auto called = instance.CallWithEvent(function, event); !called) {
            Fail(&instance, instance.GetPath(), called.error());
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
        if (replaced) {
            Swap();
            // `save` or `stop` may have removed the component
            if (TryGetScene() == nullptr) {
                return;
            }
        }
        if (_failed) {
            return;
        }
        if (!_instance) {
            Start({});
        }
        const IntrusivePtr<ScriptInstance> instance = _instance;
        // `start` may have spent the frame's budget or removed the node
        if (_failed || !instance || GetNode().IsPendingRemoval() || !((*instance).*has) || instance->IsFrameSpent()) {
            return;
        }
        if (const auto called = instance->Call(hook, deltaTime); !called) {
            Fail(instance.Get(), instance->GetPath(), called.error());
        }
    }

    void ScriptComponent::Start(const LuauRef& state) {
        // `save` of a reload may have removed the node
        if (_script.empty() || GetNode().IsPendingRemoval()) {
            return;
        }
        _startedPath = _script;
        const String path = _script;
        // Held: the chunk may remove the scene
        const IntrusivePtr<ScriptRuntime> runtime(&GetScene().GetOrMakeSystem<ScriptSystem>().GetRuntime());
        IntrusivePtr<ScriptClass> scriptClass = runtime->GetClass(path);
        // The chunk may have run: it may have removed the component or changed `script`
        if (TryGetScene() == nullptr || _script != path) {
            return;
        }
        UseClass(std::move(scriptClass));
        if (!_class->IsLoaded()) {
            Fail(nullptr, path, _class->GetReadError());
            return;
        }
        auto created = runtime->CreateInstance(*this, _class);
        if (!created) {
            Fail(nullptr, path, created.error());
            return;
        }
        // The class's `__index` may have run too
        if (TryGetScene() == nullptr || _script != path) {
            return;
        }
        const IntrusivePtr<ScriptInstance> instance = std::move(*created);
        _instance = instance;
        if (!CallIfPresent(*instance, ScriptHook::start) || _instance != instance) {
            return;
        }
        if (state) {
            // The file may have lost its `restore` since a state dump kept the state
            if (Has(*instance, ScriptHook::restore)) {
                if (const auto restored = instance->Call(ScriptHook::restore, state); !restored) {
                    Fail(instance.Get(), instance->GetPath(), restored.error());
                }
            }
            if (_failed || _instance != instance) {
                return;
            }
        }
        instance->hasUpdate = Has(*instance, ScriptHook::update);
        instance->hasFixedUpdate = !_failed && Has(*instance, ScriptHook::fixedUpdate);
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
        if (!Has(instance, ScriptHook::save)) {
            return {};
        }
        const auto restores = _class->HasMethod(ScriptHook::restore);
        if (!restores) {
            Fail(&instance, instance.GetPath(), restores.error());
            return {};
        }
        if (!*restores) {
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

}  // namespace BECore
