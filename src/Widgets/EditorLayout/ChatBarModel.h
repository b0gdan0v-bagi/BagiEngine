#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    /// What `ChatBarPanel.xml` binds to besides the play state
    struct ChatBarView {
        BE_CLASS(ChatBarView)

        /// A tap on the game picture picks a node instead of playing: the input mode in effect is Edit
        BE_REFLECT_FIELD bool pointing = false;
    };

    /**
     * @brief The model of the Chat layout's bar (an asset of the window kind `Bar`): the input mode of the viewport, which that layout shows no other way
     *
     * The choice is the viewport toolbar's (`ViewportToolbarRegistry`); the bar changes it with `viewport.inputMode`, so the model runs no command.
     */
    class ChatBarModel : public IPanelModel {
        BE_CLASS(ChatBarModel)
    public:
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

    private:
        ChatBarView _view;
    };

}  // namespace BECore
