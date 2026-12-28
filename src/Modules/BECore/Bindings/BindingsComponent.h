#pragma once

#include <BECore/Bindings/BindingRunner.h>
#include <BECore/Bindings/BindingUi.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>

namespace BECore {

    class ConfigManager;
    class SceneNode;
    struct TypeInfo;

    namespace ConfigEvents {
        struct ConfigChangedEvent;
    }  // namespace ConfigEvents

    /// Where one state machine of a `BindingsComponent` is, as its field `machines` shows it
    struct BindingCurrentState {
        BE_CLASS(BindingCurrentState)

        BE_REFLECT_FIELD PoolString machine;
        /// Empty before the start
        BE_REFLECT_FIELD PoolString state;
    };

    /// A started machine of a `BindingsComponent` as a state dump keeps it
    struct BindingSavedMachine {
        BE_CLASS(BindingSavedMachine)

        BE_REFLECT_FIELD PoolString machine;
        BE_REFLECT_FIELD PoolString state;
        BE_REFLECT_FIELD uint64_t transitions = 0;
        BE_REFLECT_FIELD uint64_t ignored = 0;
    };

    /**
     * @brief Runs a bindings document in a scene (`Bindings/CLAUDE.md`, "The component")
     *
     * The config `document` is loaded at attach and read again after a change of it. Its events count while the component is enabled, in the tree of the active scene
     * and the scenes are not edited. A call it makes may remove or destroy it.
     */
    class BindingsComponent : public IComponent, public IBindingHost {
        BE_CLASS(BindingsComponent, ICON = mouse - pointer - click, CATEGORY = logic)
    public:
        BindingsComponent() = default;
        ~BindingsComponent() override;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(config)) PoolString _document;  ///< the name of a bindings config
        /// For the inspector and a tool to read: one per machine of what runs. The component writes it when a state changes, replaces what another writes, and no scene file holds it
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) Vector<BindingCurrentState> _machines;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }

        /// The run state is the started machines, under the name of the document they are of (`Bindings/CLAUDE.md`, "The component")
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;

        bool IsFieldSaved(StringView field) const override {
            return field != "machines";
        }

        /// Runs @p bindings from now on, in the place of what runs; the machines of a document of the same name go on where they were. For a test, whose environment
        /// mounts no config of a game. Between the calls of the runner
        BE_CPP_ONLY("a call carries no LinkedBindings") void Use(IntrusivePtr<const LinkedBindings> bindings);

        /// Reads `document` from @p configs from now on, in the place of the program's; @p configs outlives the component. For a test with a folder of its own
        BE_CPP_ONLY("a call carries no ConfigManager") void UseConfigs(const ConfigManager& configs) {
            _configs = &configs;
        }

        /// The field `machines`
        BE_CPP_ONLY("tools and tests: the states of the machines") [[nodiscard]] const Vector<BindingCurrentState>& MachineStates() const {
            return _machines;
        }

        /// What runs; null while no document was accepted
        BE_CPP_ONLY("a call carries no BindingRunner") [[nodiscard]] const BindingRunner* GetRunner() const {
            return _runner.Get();
        }

        [[nodiscard]] TypedRef FindLevel(LevelIndex level) override;
        [[nodiscard]] bool CountsEvents() const override;
        /// True while the component is in the tree of a scene: one removed, or on a node that was taken out, runs nothing
        [[nodiscard]] bool IsAlive() const override;
        void OnStateEntered(size_t machine) override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        /// Reads `document` and runs it; a refused one leaves what runs
        void Load();
        /// The read that a change of `document` or of its config has asked for, when one waits
        void ReloadIfAsked();
        /// Makes `machines` say what the runner has; empty with no runner
        void ShowMachines();
        /// The component of @p type or of a type derived from it that the level stands for: the one on the own node, else the first of the scene
        [[nodiscard]] TypedRef FindComponentLevel(LevelIndex level, const TypeInfo& type);
        void WarnUnresolvedLevels();
        /// Asks for the next frame: the state a machine is in now has to be looked at
        static void RequestFrame();

        BindingUi _ui{*this};
        IntrusivePtr<BindingRunner> _runner;
        /// Per level, the component of the scene that was found elsewhere than on the own node: a found one costs no walk of the tree at the next use
        Array<IntrusivePtr<IComponent>, kMaxContextLevels> _found;
        /// Null for the configs of the program
        const ConfigManager* _configs = nullptr;
        /// What ReadRunState() read, on the detached component of a state dump load
        String _dumpedDocument;
        Vector<BindingSavedMachine> _dumpedMachines;
        bool _reload = false;
        /// The levels of what runs have not been looked at after an update yet
        bool _checkLevels = false;
    };

}  // namespace BECore
