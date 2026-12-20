#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    class IControllableApp;
#if BE_WITH_EDITOR
    class AppEditorTools;
#endif

    /**
     * @brief Base interface for a self-contained game.
     *
     * Each concrete game lives outside the engine, in its own module, derives from IApp
     * and is auto-registered into AbstractFactory<IApp> via BE_CLASS reflection.
     *
     * Lifecycle:
     *   - Start()  — called when the game becomes active. The corresponding scene
     *                (GetSceneName()) is set active in SceneManager just before, except
     *                in a Play of a game that says PlaysOpenScene().
     *   - Stop()   — called before another game becomes active.
     *   - Reset()  — restart a session without changing the active scene.
     */
    class IApp : public RefCounted {
        BE_CLASS(IApp, FACTORY_BASE)
    public:
        IApp() = default;
        ~IApp() override = default;

        /// Unique identifier — also used as the display label and config key.
        virtual PoolString GetName() const = 0;

        /// Name of the Scene (in config/SceneConfig.xml) the game wants active. Empty (the default) is an app with no scene of its own: a switch to it and a Play of
        /// it keep the open scene, `list_games` writes an empty `scene`, and the export and the Scenes panel count no scene as its own
        virtual PoolString GetSceneName() const {
            return {};
        }

        /// True for a game whose every scene can be played on its own: the editor's Play then runs the scene that is open instead of showing GetSceneName(). A game whose
        /// Start() relies on its own scene keeps false. A switch to the game and a start in the Game run mode show GetSceneName() either way
        [[nodiscard]] virtual bool PlaysOpenScene() const {
            return false;
        }

        virtual void Start() {}
        virtual void Stop() {}
        virtual void Reset() {}

        /// The interface of the external control API (state, actions, perform), or nullptr when the game cannot be driven
        /// from outside. The engine asks through this call instead of casting, so it never names a concrete game.
        virtual IControllableApp* AsControllable() {
            return nullptr;
        }

#if BE_WITH_EDITOR
        /// Where the game adds its editor commands, debug panels and component categories (`.claude/rules/games-editor-tools.md`), called each time it has become active, after Start().
        /// It exists only in a build with the editor, so a game guards its override with `#if BE_WITH_EDITOR` too. A command that changes the state goes through
        /// ControlledReset / ControlledAction / ControlledSetState, or a recording does not replay
        virtual void RegisterEditorTools(AppEditorTools& /*tools*/) {}

        /// An agent in the editor's chat is asked to change this game's content through the editor's tools, never its code (a content showcase: the demo). A game repository says yes for itself;
        /// the engine names no game. Editor builds only, so an override is guarded with `#if BE_WITH_EDITOR` too
        [[nodiscard]] virtual bool AgentsEditContent() const {
            return false;
        }
#endif
    };

}  // namespace BECore
