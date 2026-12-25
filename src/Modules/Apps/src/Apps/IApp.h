#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    class IControllableApp;
    class IDeserializer;
    class ISerializer;
#if BE_WITH_EDITOR
    class AppEditorTools;
#endif

    /**
     * @brief Base interface for a self-contained app.
     *
     * Each concrete app lives outside the engine, in its own module, derives from IApp
     * and is auto-registered into AbstractFactory<IApp> via BE_CLASS reflection.
     *
     * Lifecycle:
     *   - Start()  — called when the app becomes active. The corresponding scene
     *                (GetSceneName()) is set active in SceneManager just before, except
     *                in a Play of an app that says PlaysOpenScene().
     *   - Stop()   — called before another app becomes active.
     *   - Reset()  — restart a session; which scene is shown after it is the app's choice.
     */
    class IApp : public RefCounted {
        BE_CLASS(IApp, FACTORY_BASE)
    public:
        IApp() = default;
        ~IApp() override = default;

        /// Unique identifier — also used as the display label and config key.
        virtual PoolString GetName() const = 0;

        /// Name of the Scene (in config/SceneConfig.xml) the app wants active. Empty (the default) is an app with no scene of its own: a switch to it and a Play of
        /// it keep the open scene, `list_apps` writes an empty `scene`, and the export and the scene switcher count no scene as its own
        virtual PoolString GetSceneName() const {
            return {};
        }

        /// True for an app whose every scene can be played on its own: the editor's Play then runs the scene that is open instead of showing GetSceneName(). An app whose
        /// Start() relies on its own scene keeps false. A switch to the app and a start in the Play run mode show GetSceneName() either way
        [[nodiscard]] virtual bool PlaysOpenScene() const {
            return false;
        }

        virtual void Start() {}
        virtual void Stop() {}
        virtual void Reset() {}

        /// The interface of the external control API (state, actions, perform), or nullptr when the app cannot be driven
        /// from outside. The engine asks through this call instead of casting, so it never names a concrete app.
        virtual IControllableApp* AsControllable() {
            return nullptr;
        }

        /// For a state dump (`BECore/Dump/CLAUDE.md`): writes what the app holds outside its nodes, the UI variables and the windows, and answers true.
        /// False (the default) is an app without the hook, and nothing it wrote is kept
        virtual bool SaveRunState(ISerializer& /*serializer*/) {
            return false;
        }

        /**
         * @brief Takes back what SaveRunState() wrote, on a load of a state dump; false when the app does not take it
         *
         * Called after the scenes, the clock, the UI variables and the windows stand, so after `ScenesRestoredEvent`: pointers into a scene are
         * already looked up again. The data comes from a file and is untrusted. The reader is strict, and what it finds wrong may show only
         * after the return (an element nobody read). A false or a reader error is a row of the answer of `state_load`; the rest stays loaded.
         */
        virtual bool LoadRunState(IDeserializer& /*deserializer*/) {
            return false;
        }

#if BE_WITH_EDITOR
        /// Where the app adds its editor commands, debug panels and component categories (`.claude/rules/apps-editor-tools.md`), called each time it has become active, after Start().
        /// It exists only in a build with the editor, so an app guards its override with `#if BE_WITH_EDITOR` too. A command that changes the state goes through
        /// ControlledReset / ControlledAction / ControlledSetState, or a recording does not replay
        virtual void RegisterEditorTools(AppEditorTools& /*tools*/) {}

        /// An agent in the editor's chat is asked to change this app's content through the editor's tools, never its code (a content showcase: the demo). An app repository says yes for itself;
        /// the engine names no app. Editor builds only, so an override is guarded with `#if BE_WITH_EDITOR` too
        [[nodiscard]] virtual bool AgentsEditContent() const {
            return false;
        }
#endif
    };

}  // namespace BECore
