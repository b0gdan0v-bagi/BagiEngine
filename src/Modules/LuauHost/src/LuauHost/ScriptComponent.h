#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scripting/ScriptFields.h>
#include <BECore/Types/Types.h>
#include <LuauHost/ScriptProfiler.h>
#include <cstdint>

namespace BECore {

    class EventView;
    class LuauRef;
    class ScriptClass;
    class ScriptInstance;
    struct ScriptMessage;

    namespace SceneEvents {
        struct SceneUpdateEvent;
        struct SceneFixedUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief Runs a Luau script on its node while the scene plays (`LuauHost/CLAUDE.md`, "The component")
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
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly, hidden) ScriptFieldList _declared{&_values};
        /// Stored values that are not used and what is wrong with the declarations; no member while there is none
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) ScriptFieldWarnings _warning{&_values};
        /// The last error of this instance, empty when well; never saved
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) String _error;

        void Initialize() override;
        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        [[nodiscard]] bool IsFieldSaved(StringView field) const override;

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        /// The file of its script was read again: the code or the read error changed
        void OnScriptRead();

        /// An event reached a handler of @p instance: it runs while the component is enabled and its scene active
        void Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event);

        /// The same for a script event and a listener of @p instance; its error names the sender
        void Hear(ScriptInstance& instance, const LuauRef& function, const ScriptMessage& message);

    private:
        struct AppliedField {
            String name;
            ScriptFieldValue value;
        };

        /// Gives `values` the declarations of `script`; nothing while they are those of that path already
        void AttachSchema();
        /// Sets on the instance the declared fields whose value moved since it was last set, so that the others keep what the script gave them
        void ApplyFields();
        /// One warning with every stored value that no declared field reads
        void WarnUnusedValues(StringView path) const;
        /// What `content_validate` says of the declarations and the stored values, against the text @p source of the script
        void ReportFieldProblems(StringView source, ComponentProblems& problems) const;
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        /// Starts the script when nothing runs, then calls the frame hook @p hook when the instance has it
        void Tick(ScriptHook hook, bool ScriptInstance::* has, float deltaTime);
        /// Makes an instance and calls `start`, then `restore` with @p state when it is not empty
        void Start(const LuauRef& state);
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
        /// The version of `_class` that was started
        uint32_t _version = 0;
        bool _failed = false;
    };

}  // namespace BECore
