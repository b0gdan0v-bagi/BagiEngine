#pragma once

#include <Apps/AppEditorTools.h>
#include <Apps/IApp.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>

namespace BECore {

    /**
     * @brief Owns one instance of every registered IApp and tracks the selected one and the active one.
     *
     * The selected app is the one the program is on. It is active while it runs: always, except while the scenes are edited (`PlaySession`, whose host this
     * is), where its scene is the active one, it has not been started and no app is active.
     *
     * Activation sequence (SwitchTo in a Play):
     *   1. Stop() the previously active app.
     *   2. Tell SceneManager to make the new app's scene active.
     *   3. Start() the new app.
     * With the editor its tools (AppEditorTools) are cleared before 1 and registered after 3.
     */
    class AppManager : public Singleton<AppManager>, public IPlayHost {
        friend class Singleton<AppManager>;

    public:
        void Initialize();
        void Shutdown();

        /// Select an app by GetName() and, unless the scenes are edited, activate it. No-op if name is unknown or already selected.
        void SwitchTo(PoolString name);

        /// Restart the currently active app (calls IApp::Reset()).
        void ResetActive();

        /// The app that runs; null without one, as while the scenes are edited
        IApp* GetActive() const {
            return _active.Get();
        }

        /// The app the program is on, running or not
        IApp* GetSelected() const {
            return _selected.Get();
        }

        /// Activates the selected app: on its scene, or on the active one when it says PlaysOpenScene()
        void StartPlay() override;

        /// Stops the active app, which stays selected, and ends a recording of it
        void StopPlay() override;

        /// Shows the selected app's scene when a SwitchTo() of the Play chose another app than the one it started
        void ScenesRestored() override;

        const Vector<IntrusivePtr<IApp>>& GetAll() const {
            return _apps;
        }

#if BE_WITH_EDITOR
        /// The editor commands and panels of the active app; empty without one
        [[nodiscard]] AppEditorTools& GetEditorTools() {
            return _editorTools;
        }
#endif

    private:
        AppManager() = default;
        ~AppManager() override = default;

        IntrusivePtr<IApp> FindApp(PoolString name) const;
        void ShowSelectedScene() const;
        void ActivateSelected();
        /// Clears the editor tools and calls Stop() of the active app, which GetActive() answers until the caller replaces it
        void StopActive();

        Vector<IntrusivePtr<IApp>> _apps;
        IntrusivePtr<IApp> _selected;
        IntrusivePtr<IApp> _active;
        /// The app selected when the Play began; null without a Play
        IntrusivePtr<IApp> _playedApp;
        /// The binding source `app`
        PanelSourceHandle _appSource;
#if BE_WITH_EDITOR
        AppEditorTools _editorTools;
#endif
    };

}  // namespace BECore
