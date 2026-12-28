#include "BindingsComponent.h"

#include <BECore/Bindings/BindingSources.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/ConfigEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/BindingsComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kDocumentField = "document";
        constexpr StringView kMachinesField = "machines";

        constexpr StringView kRunDocument = "document";
        constexpr StringView kRunMachines = "machines";

        [[nodiscard]] bool IsInTree(const SceneNode* node, const SceneNode& root) {
            while (node != nullptr && node != &root) {
                node = node->GetParent();
            }
            return node != nullptr;
        }

        [[nodiscard]] IComponent* FindOnNode(const SceneNode& node, const TypeInfo& type) {
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            for (const auto& component : node.GetComponents()) {
                const TypeInfo* actual = registry.Find(component->GetTypeMeta().typeHash);
                if (actual != nullptr && registry.IsDerivedFrom(*actual, type)) {
                    return component.Get();
                }
            }
            return nullptr;
        }

        /// The first in tree order: a node before its children
        [[nodiscard]] IComponent* FindInTree(const SceneNode& node, const TypeInfo& type) {
            if (IComponent* found = FindOnNode(node, type)) {
                return found;
            }
            for (const auto& child : node.GetChildren()) {
                if (IComponent* found = FindInTree(*child, type)) {
                    return found;
                }
            }
            return nullptr;
        }

    }  // namespace

    BindingsComponent::~BindingsComponent() {
        if (_runner) {
            _runner->Detach();
        }
    }

    void BindingsComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &BindingsComponent::OnUpdate>(this);
        // Not bound to the scene: a change made while it sleeps is read when it wakes
        Subscribe<ConfigEvents::ConfigChangedEvent, &BindingsComponent::OnConfigChanged>(this);
        Load();
    }

    void BindingsComponent::OnPropertyWritten(StringView field) {
        if (field.empty() || field == kDocumentField) {
            _reload = true;
            RequestFrame();
        } else if (field == kMachinesField) {
            ShowMachines();
        }
    }

    void BindingsComponent::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        // Only noted: a new runner connects event subscriptions, which no handler of an event may do
        if (event.name == _document) {
            _reload = true;
            RequestFrame();
        }
    }

    void BindingsComponent::SaveRunState(ISerializer& serializer, RunStateNotes& /*notes*/) {
        if (!_runner) {
            return;
        }
        const Vector<LinkedMachine>& machines = _runner->Bindings().machines;
        Vector<BindingSavedMachine> saved;
        saved.reserve(machines.size());
        for (size_t i = 0; i < machines.size(); ++i) {
            const BindingMachineStatus status = _runner->MachineStatus(i);
            if (status.started) {
                BindingSavedMachine machine;
                machine.machine = machines[i].id;
                machine.state = status.state;
                machine.transitions = status.transitions;
                machine.ignored = status.ignored;
                saved.push_back(machine);
            }
        }
        if (!saved.empty()) {
            Ser::Save(serializer, _runner->Bindings().documentName, kRunDocument);
            Ser::Save(serializer, saved, kRunMachines);
        }
    }

    bool BindingsComponent::ReadRunState(IDeserializer& deserializer) {
        Ser::Load(deserializer, _dumpedDocument, kRunDocument);
        Ser::Load(deserializer, _dumpedMachines, kRunMachines);
        return !_dumpedDocument.empty() && !_dumpedMachines.empty();
    }

    void BindingsComponent::ApplyRunState(const IComponent& dumped) {
        const BindingsComponent& kept = static_cast<const BindingsComponent&>(dumped);
        // The load may have written another `document`, whose read still waits for an update
        ReloadIfAsked();
        // Ids of another document may collide with these
        if (!_runner || _runner->Bindings().documentName != kept._dumpedDocument) {
            return;
        }
        for (const BindingSavedMachine& saved : kept._dumpedMachines) {
            _runner->Resume(saved.machine, saved.state, saved.transitions, saved.ignored);
        }
        ShowMachines();
        RequestFrame();
    }

    void BindingsComponent::ReloadIfAsked() {
        if (!_reload) {
            return;
        }
        _reload = false;
        if (_document.Empty() && _runner) {
            _runner->Detach();
            _runner.Reset();
            ShowMachines();
        }
        Load();
    }

    void BindingsComponent::Load() {
        if (_document.Empty()) {
            return;
        }
        const ConfigManager& configs = _configs != nullptr ? *_configs : CoreManager::GetConfigManager();
        // The loader says in the log why it refuses
        if (auto loaded = LoadBindings(configs, _document.ToStringView())) {
            Use(std::move(*loaded));
        }
    }

    void BindingsComponent::Use(IntrusivePtr<const LinkedBindings> bindings) {
        auto next = New<BindingRunner>(std::move(bindings), static_cast<IBindingHost&>(*this));
        if (_runner) {
            if (_runner->Bindings().documentName == next->Bindings().documentName) {
                next->Inherit(*_runner);
            }
            _runner->Detach();
        }
        _runner = std::move(next);
        ShowMachines();
        _ui.Reset(_runner->Bindings().documentName);
        _found.fill({});
        _checkLevels = true;
        RequestFrame();
    }

    void BindingsComponent::ShowMachines() {
        _machines.clear();
        if (!_runner) {
            return;
        }
        const Vector<LinkedMachine>& machines = _runner->Bindings().machines;
        _machines.reserve(machines.size());
        for (size_t i = 0; i < machines.size(); ++i) {
            BindingCurrentState current;
            current.machine = machines[i].id;
            current.state = _runner->MachineStatus(i).state;
            _machines.push_back(current);
        }
    }

    void BindingsComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        // A call of the runner may remove this component and let go of the last other reference to it
        const IntrusivePtr<BindingsComponent> self(this);
        ReloadIfAsked();
        if (!_runner) {
            return;
        }
        _runner->Refresh();
        if (_runner->Update()) {
            RequestFrame();
        }
        if (_checkLevels && IsAlive()) {
            _checkLevels = false;
            WarnUnresolvedLevels();
        }
    }

    TypedRef BindingsComponent::FindLevel(LevelIndex level) {
        if (!IsAlive()) {
            return {};
        }
        const ContextLevel& declared = _runner->Bindings().levels.Levels()[level];
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        if (declared.type == registry.Find(BindingUi::GetStaticTypeMeta().typeHash)) {
            _ui.Refresh();
            return TypedRef::Of(_ui);
        }
        const PanelDataSources& sources = GetBindingSources();
        if (sources.Contains(declared.name)) {
            return sources.Find(declared.name);
        }
        const TypeInfo* component = registry.Find(IComponent::GetStaticTypeMeta().typeHash);
        if (component != nullptr && registry.IsDerivedFrom(*declared.type, *component)) {
            return FindComponentLevel(level, *declared.type);
        }
        return {};
    }

    TypedRef BindingsComponent::FindComponentLevel(LevelIndex level, const TypeInfo& type) {
        if (IComponent* own = FindOnNode(GetNode(), type)) {
            return TypedRef::Of(*own);
        }
        const SceneNode& root = GetScene().GetRootNode();
        IntrusivePtr<IComponent>& found = _found[level];
        if (found && IsInTree(found->TryGetNode(), root)) {
            return TypedRef::Of(*found);
        }
        found.Reset();
        IComponent* elsewhere = FindInTree(root, type);
        if (elsewhere == nullptr) {
            return {};
        }
        // Two bindings components that held each other would never die
        if (elsewhere->Cast<BindingsComponent>() == nullptr) {
            found = IntrusivePtr<IComponent>(elsewhere);
        }
        return TypedRef::Of(*elsewhere);
    }

    bool BindingsComponent::CountsEvents() const {
        return IsAlive() && IsEnabled() && IsSceneActive() && !CoreManager::GetPlaySession().IsEditing();
    }

    bool BindingsComponent::IsAlive() const {
        Scene* scene = TryGetScene();
        return scene != nullptr && IsInTree(TryGetNode(), scene->GetRootNode());
    }

    void BindingsComponent::OnStateEntered(size_t machine) {
        // The field is public, and an assignment of it in C++ passes OnPropertyWritten by, so its size is not trusted
        if (machine < _machines.size()) {
            _machines[machine].state = _runner->MachineStatus(machine).state;
        } else {
            ShowMachines();
        }
        RequestFrame();
    }

    void BindingsComponent::WarnUnresolvedLevels() {
        const Span<const ContextLevel> levels = _runner->Bindings().levels.Levels();
        for (size_t i = 0; i < levels.size(); ++i) {
            if (!FindLevel(static_cast<LevelIndex>(i))) {
                LOG_WARNING("Bindings '{}': level '{}' has no object: no binding source has its name, and the scene has no component of the type '{}'", _runner->Bindings().documentName,
                            levels[i].name, levels[i].type->Name());
            }
        }
    }

    void BindingsComponent::RequestFrame() {
        CoreManager::GetFrameDemand().Request();
    }

}  // namespace BECore
