#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class EventView;
    class LuauRef;
    class ScriptInstance;

    namespace SceneEvents {
        struct SceneUpdateEvent;
        struct SceneFixedUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief Runs a Luau script on its node while the scene plays (`LuauHost/CLAUDE.md`, "The component")
     *
     * The script is loaded and started at the first update, never at attach, so editing runs none. An error stops the instance until
     * the script or the component changes.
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

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        /// An event reached a handler of @p instance: it runs while the component is enabled and its scene active
        void Deliver(ScriptInstance& instance, const LuauRef& function, const EventView& event);

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        /// Starts the script when nothing runs, then calls the frame hook @p method when the instance has it
        void Tick(StringView method, bool ScriptInstance::* has, float deltaTime);
        void Start();
        /// Drops the instance, with `stop` when it did not fail
        void StopScript();
        /// Calls @p method of @p instance when it has one; false once it failed
        bool CallIfPresent(ScriptInstance& instance, StringView method);
        /// Whether @p instance has @p method; a failing lookup is an error of the instance
        bool Has(ScriptInstance& instance, StringView method);
        /// Logs the error; it stops this component only when @p instance and @p path are still what it runs
        void Fail(const ScriptInstance* instance, StringView path, StringView message);

        IntrusivePtr<ScriptInstance> _instance;
        /// What the last start read, to tell an inspector write of `script` from one of anything else
        String _startedPath;
        bool _failed = false;
    };

}  // namespace BECore
