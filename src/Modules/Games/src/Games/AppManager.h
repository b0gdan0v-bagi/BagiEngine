#pragma once

#include <BECore/Edit/PlaySession.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Games/GameEditorTools.h>
#include <Games/IApp.h>

namespace BECore {

    /**
     * @brief Owns one instance of every registered IApp and tracks the selected one and the active one.
     *
     * The selected game is the one the program is on. It is active while it runs: always, except while the scenes are edited (`PlaySession`, whose host this
     * is), where its scene is the active one, it has not been started and no game is active.
     *
     * Activation sequence (SwitchTo in a Play):
     *   1. Stop() the previously active game.
     *   2. Tell SceneManager to make the new game's scene active.
     *   3. Start() the new game.
     * With the editor its tools (GameEditorTools) are cleared before 1 and registered after 3.
     */
    class AppManager : public Singleton<AppManager>, public IPlayHost {
        friend class Singleton<AppManager>;

    public:
        void Initialize();
        void Shutdown();

        /// Select a game by GetName() and, unless the scenes are edited, activate it. No-op if name is unknown or already selected.
        void SwitchTo(PoolString name);

        /// Restart the currently active game (calls IApp::Reset()).
        void ResetActive();

        /// The game that runs; null without one, as while the scenes are edited
        IApp* GetActive() const {
            return _active.Get();
        }

        /// The game the program is on, running or not
        IApp* GetSelected() const {
            return _selected.Get();
        }

        /// Activates the selected game: on its scene, or on the active one when it says PlaysOpenScene()
        void StartPlay() override;

        /// Stops the active game, which stays selected, and ends a recording of it
        void StopPlay() override;

        const Vector<IntrusivePtr<IApp>>& GetAll() const {
            return _games;
        }

#if BE_WITH_EDITOR
        /// The editor commands and panels of the active game; empty without one
        [[nodiscard]] GameEditorTools& GetEditorTools() {
            return _editorTools;
        }
#endif

    private:
        AppManager() = default;
        ~AppManager() override = default;

        IntrusivePtr<IApp> FindGame(PoolString name) const;
        void ShowSelectedScene() const;
        void ActivateSelected();
        /// Clears the editor tools and calls Stop() of the active game, which GetActive() answers until the caller replaces it
        void StopActive();

        Vector<IntrusivePtr<IApp>> _games;
        IntrusivePtr<IApp> _selected;
        IntrusivePtr<IApp> _active;
        /// The binding source `game`
        PanelSourceHandle _gameSource;
#if BE_WITH_EDITOR
        GameEditorTools _editorTools;
#endif
    };

}  // namespace BECore
