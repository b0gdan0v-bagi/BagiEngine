#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <LuauHost/LuauData.h>
#include <LuauHost/ScriptProfiler.h>
#include <cstdint>

namespace BECore {

    class EventView;
    class LuauRef;
    class ScriptClass;
    class ScriptInstance;

    namespace SceneEvents {
        struct SceneUpdateEvent;
        struct SceneFixedUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief Runs a Luau script on its node while the scene plays (`LuauHost/CLAUDE.md`, "The component")
     *
     * The script is loaded and started at the first update, never at attach, so editing runs none. An error stops the instance until
     * the script, its file or the component changes. A changed file replaces the instance at the next update.
     */
    class ScriptComponent : public IComponent {
        BE_CLASS(ScriptComponent, ICON = file - code, CATEGORY = logic)
    public:
        ScriptComponent();
        ~ScriptComponent() override;

        /// The virtual path of the `.luau` file
        BE_REFLECT_FIELD String _script;
        /// The last error of this instance, empty when well; never saved
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) String _error;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        [[nodiscard]] bool IsFieldSaved(StringView field) const override;
        /// Whether it runs or has stopped with an error, what `save` gives and the state of `math.random` (`src/LuauHost/CLAUDE.md`)
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        /// `start`, then `restore`, of a script that ran at the dump
        void StartRunState(const IComponent& dumped) override;
        void ApplyRunState(const IComponent& dumped) override;

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        /// The file of its script was read again: the code or the read error changed
        void OnScriptRead();

        /// An event reached a handler of @p instance: it runs while the component is enabled and its scene active
        void Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event);

    private:
        /// What a run state holds, in the detached component that read it
        struct KeptRun {
            /// Of a script an error had stopped, which a load leaves stopped
            Optional<String> error;
            uint64_t random = 0;
            /// What `save` gave
            Optional<LuauData> state;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        /// Starts the script when nothing runs, then calls the frame hook @p hook when the instance has it
        void Tick(ScriptHook hook, bool ScriptInstance::* has, float deltaTime);
        /// Makes an instance and calls `start`, then `restore` with @p state when it is not empty
        void Start(const LuauRef& state);
        /// Drops the instance, with `stop` when it did not fail
        void StopScript();
        /// Replaces the instance by one of the new code, with what `save` and `restore` keep
        void Swap();
        /// What `save` of @p instance gave, when the new code can `restore` it; empty otherwise
        [[nodiscard]] LuauRef SaveState(ScriptInstance& instance);
        void UseClass(IntrusivePtr<ScriptClass> scriptClass);
        void ReleaseClass();
        /// Makes `error` the read error of the class, else the one of the run
        void ShowError();
        /// Writes what `save` of @p instance gives; what a load will not bring back goes to @p notes
        void SaveScriptData(ScriptInstance& instance, ISerializer& serializer, RunStateNotes& notes);
        /// Stopped by @p error as an instance of a dump was, with the file held so that a change of it starts the script
        void StartStopped(const String& error);
        /// Calls @p hook of @p instance when it has one; false once it failed
        bool CallIfPresent(ScriptInstance& instance, ScriptHook hook);
        /// Whether @p instance has @p hook; a failing lookup is an error of the instance
        bool Has(ScriptInstance& instance, ScriptHook hook);
        /// Logs the error; it stops this component only when @p instance and @p path are still what it runs
        void Fail(const ScriptInstance* instance, StringView path, StringView message);

        /// The file `script` names, from its first start on, whether it could be loaded or not
        IntrusivePtr<ScriptClass> _class;
        IntrusivePtr<ScriptInstance> _instance;
        /// What the last start read, to tell an inspector write of `script` from one of anything else
        String _startedPath;
        String _runError;
        UniquePtr<KeptRun> _kept;
        /// The version of `_class` that was started
        uint32_t _version = 0;
        bool _failed = false;
    };

}  // namespace BECore
