#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    class EditorPlayModel;

    /// What the toolbar and phone bar assets bind to: the state of the editor's play model as flags the buttons read, the speed of the game and the texts of the
    /// play buttons, the last workspace applied and whether the undo target has a step to take back
    struct MainToolbarView {
        BE_CLASS(MainToolbarView)

        BE_REFLECT_FIELD bool stopped = true;
        BE_REFLECT_FIELD bool playing = false;
        BE_REFLECT_FIELD bool paused = false;
        BE_REFLECT_FIELD bool canPause = false;
        BE_REFLECT_FIELD bool canStep = false;
        BE_REFLECT_FIELD bool canSetSpeed = false;
        BE_REFLECT_FIELD double speed = 1.0;  // game seconds per real second; a double, as the numbers of an asset's condition are
        BE_REFLECT_FIELD String speedLabel = "1x";
        // Each says what a disabled button needs before it can be pressed, else what it does
        BE_REFLECT_FIELD String pauseTooltip;
        BE_REFLECT_FIELD String stepTooltip;
        BE_REFLECT_FIELD String speedTooltip;
        BE_REFLECT_FIELD bool hasWorkspace = false;  // false with no host; no button of the engine reads the workspace fields, an app's copy of the asset may
        BE_REFLECT_FIELD PoolString workspace = EnumUtils<EditorWorkspace>::ToPoolString(EditorWorkspace::Scene);
        BE_REFLECT_FIELD bool hasAppWorkspaces = false;  // the app declares some, so the slot with their buttons shows
        BE_REFLECT_FIELD bool hasChatColumn = false;
        BE_REFLECT_FIELD bool chatColumnShown = false;  // false with no column
        BE_REFLECT_FIELD bool canUndo = false;
        BE_REFLECT_FIELD String undoTooltip = "Nothing to undo";  // what the Undo button says, disabled or not
    };

    /**
     * @brief The model of the main toolbar (an asset of the window kind `Bar`): a copy of the host's `EditorPlayModel` and last applied workspace in `Update`,
     * and of what the undo target (`EditorUndo.h`) can take back
     *
     * The buttons run commands that others own, so the model runs none. With no host the view is a stopped game, and every button that needs the game is
     * disabled.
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
        void UpdatePlay(const EditorPlayModel& play);

        MainToolbarView _view;
        double _labelledSpeed = 1.0;  // the speed `speedLabel` was made of
    };

}  // namespace BECore
