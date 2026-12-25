#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    /// What `MainToolbarPanel.xml` binds to: the state of the editor's play model as flags the buttons read, the speed of the game and the last workspace applied
    struct MainToolbarView {
        BE_CLASS(MainToolbarView)

        BE_REFLECT_FIELD bool stopped = true;
        BE_REFLECT_FIELD bool playing = false;
        BE_REFLECT_FIELD bool paused = false;
        BE_REFLECT_FIELD bool canPause = false;
        BE_REFLECT_FIELD bool canStep = false;
        BE_REFLECT_FIELD bool canSetSpeed = false;
        BE_REFLECT_FIELD double speed = 1.0;         // game seconds per real second; a double, as the numbers of an asset's condition are
        BE_REFLECT_FIELD bool hasWorkspace = false;  // false with no host; no button of the engine reads the workspace fields, an app's copy of the asset may
        BE_REFLECT_FIELD PoolString workspace = EnumUtils<EditorWorkspace>::ToPoolString(EditorWorkspace::Scene);
        BE_REFLECT_FIELD bool hasAppWorkspaces = false;  // the app declares some, so the slot with their buttons shows
        BE_REFLECT_FIELD bool hasChatColumn = false;
        BE_REFLECT_FIELD bool chatColumnShown = false;  // false with no column
    };

    /**
     * @brief The model of the main toolbar (an asset of the window kind `Bar`): a copy of the host's `EditorPlayModel` and last applied workspace in `Update`
     *
     * The buttons run `workspace.*` and `play.*`, which `EditorLayoutWidget` owns, so the model runs no command. With no host the
     * view is a stopped game, and every button that needs the game is disabled.
     */
    class MainToolbarModel : public IPanelModel {
        BE_CLASS(MainToolbarModel)
    public:
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const MainToolbarView& GetView() const {
            return _view;
        }

    private:
        MainToolbarView _view;
    };

}  // namespace BECore
