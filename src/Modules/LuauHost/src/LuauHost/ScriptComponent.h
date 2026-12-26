#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scripting/ScriptFields.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <LuauHost/LuauData.h>
#include <LuauHost/ScriptProfiler.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class EventView;
    class LuauRef;
    class ScriptClass;
    struct LuauArguments;
    class ScriptInstance;
    struct ScriptMessage;

    namespace SceneEvents {
        struct SceneUpdateEvent;
        struct SceneFixedUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief Runs a Luau script on its node while the scene plays (`LuauHost/CLAUDE.md`, "The component")
     *
     * A node holds any number of them, each with its own instance, values and error, the same file twice too.
     *
     * The script is loaded and started at the first update, never at attach, so editing runs none. An error stops the instance until
     * the script, its file or the component changes. A changed file replaces the instance at the next update.
     *
     * The fields the script declares are read from its file without running it, so `values` are edited while no script runs.
     */
    class ScriptComponent : public IComponent {
        BE_CLASS(ScriptComponent, ICON = file - code, CATEGORY = logic)
    public:
        ScriptComponent();
        ~ScriptComponent() override;

        /// The virtual path of the `.luau` file
        BE_REFLECT_FIELD String _script;
        /// What was written into the fields the script declares; the other fields follow their defaults
        BE_REFLECT_FIELD ScriptFieldValues _values;
        /// Every declared field with what it holds, so that a client reads what it can set
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly, hidden) ScriptFieldList _declared{&_values, this};
        /// Stored values that are not used, what is wrong with the declarations and the links that are not set or name no node; no member while there is none
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) ScriptFieldWarnings _warning{&_values, this};
        /// The last error of this instance, empty when well; never saved
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) String _error;

        void Initialize() override;
        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        [[nodiscard]] bool IsFieldSaved(StringView field) const override;
        /// Whether it runs or has stopped with an error, what `save` gives and the state of `math.random` (`src/LuauHost/CLAUDE.md`)
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        /// `start` of a script that ran at the dump; its `restore` is ApplyRunState()'s, when every node stands
        void StartRunState(const IComponent& dumped) override;
        void ApplyRunState(const IComponent& dumped) override;

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        [[nodiscard]] bool AllowsSeveral() const override {
            return true;
        }

        [[nodiscard]] StringView GetInstanceLabel() const override {
            return _script;
        }

        /// The instance that runs, or that an error stopped; null before the first start and after a start that made none
        BE_CPP_ONLY("engine: the script state") [[nodiscard]] ScriptInstance* GetInstance() const {
            return _instance.Get();
        }

        /// The file of its script was read again: the code or the read error changed
        BE_CPP_ONLY("engine: ScriptRuntime") void OnScriptRead();

        /// An event reached a handler of @p instance: it runs while the component is enabled and its scene active
        BE_CPP_ONLY("engine: ScriptRuntime") void Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event);

        /// The same for a script event and a listener of @p instance; its error names the sender
        BE_CPP_ONLY("engine: ScriptRuntime") void Hear(ScriptInstance& instance, const LuauRef& function, const ScriptMessage& message);

        /**
         * @brief `node:call` as this script answers it: started first when nothing runs, a disabled one too
         *
         * Calls its function @p method with @p arguments of the running thread and leaves what it returns on top of it, giving the count.
         * An error of the method is the caller's and does not stop the script. Empty when the script has no such function, with no message made: a node
         * asks its next script then, in a steady frame too.
         */
        BE_CPP_ONLY("engine: ScriptRuntime; a script uses node:call") [[nodiscard]] std::expected<Optional<int>, ScriptError> CallFromScript(StringView method, LuauArguments arguments);

    private:
        struct AppliedField {
            String name;
            ScriptFieldValue value;
        };

        /// Gives `values` the declarations of `script`; nothing while they are those of that path already
        void AttachSchema();
        /**
         * @brief Sets on the instance the declared fields whose value moved since it was last set, so that the others keep what the script gave them
         *
         * A link is looked up here and so only when it is set, not each frame.
         */
        void ApplyFields();
        /// One warning with every stored value that no declared field reads
        void WarnUnusedValues(StringView path) const;
        /// What `content_validate` says of the declarations and the stored values, against the text @p source of the script
        void ReportFieldProblems(StringView source, ComponentProblems& problems) const;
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
        /// Starts the script when nothing runs, and replaces the instance by one of a changed file
        void StartIfNeeded();
        /// Makes an instance and calls `start`, then `restore` with @p state when it is not empty
        void Start(const LuauRef& state);
        /// Calls `restore` of @p instance with @p state, when there are both
        void Restore(ScriptInstance& instance, const LuauRef& state);
        /// The first part of a start: the class of `script` and an instance of it, null when there is none to start
        [[nodiscard]] IntrusivePtr<ScriptInstance> MakeInstance(const String& path);
        /// Drops the instance, with `stop` when it did not fail
        void StopScript();
        /// Whether a handler of @p instance may be called now; what arrives otherwise is lost
        [[nodiscard]] bool CanHear(ScriptInstance& instance) const;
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
        /// The path the schema of `values` was taken for
        String _schemaPath;
        /// The fields the instance was given
        Vector<AppliedField> _applied;
        String _runError;
        UniquePtr<KeptRun> _kept;
        /// `node:call` of a script that a load of a state dump starts started this one, whose own run state comes later
        bool _startedByLoad = false;
        /// A load of a state dump started the instance, and its `restore` is still to come
        bool _restoreDue = false;
        /// The version of `_class` that was started
        uint32_t _version = 0;
        bool _failed = false;
        /// While an instance is being made: script code runs then, and a call that comes back here must not make a second one
        bool _starting = false;
    };

    /// @p component when it is a ScriptComponent, else null
    [[nodiscard]] ScriptComponent* AsScript(IComponent& component);

}  // namespace BECore
