#pragma once

#include <Widgets/PanelAssets/PanelSlots.h>

namespace BECore {

    class ArtInboxPanelModel;

    /**
     * @brief The drawer of `ArtInboxPanel.xml` that the format cannot say: `artInboxVariants`, the variants of the picked order. A click only
     * picks, and is noted in the model
     */
    class ArtInboxPanelSlots {
    public:
        explicit ArtInboxPanelSlots(ArtInboxPanelModel& model) : _model(model) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

    private:
        void DrawVariants();
        void DrawPictures();
        void DrawSounds();
        void DrawModels();

        ArtInboxPanelModel& _model;
        PanelSlotHandle _variants;
    };

}  // namespace BECore
