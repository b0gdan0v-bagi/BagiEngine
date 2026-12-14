#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>

namespace BECore {

    class ArtGenPanelModel;
    class ArtGenPresetForm;
    struct ArtGenWorkflowInput;

    /// The tip of the dice of a sound's and a model's row
    inline constexpr const char* kArtGenSeedDiceTip = "Use this seed for the next Generate";

    /**
     * @brief The drawers of `GeneratePanel.xml` that the format cannot say
     *
     * Owned by `ArtGenPanelModel`, which registers them in its `Initialize` and takes them back when it dies. `artgenWorkflowInputs`: a field per input
     * of the form's workflow, or of its provider without workflows, that the service does not fill itself, typed by the input (a combo of its choices, a check, an integer, a number, a text),
     * with a reset button while the preset sets its own value; it edits the model's form in place. `artgenReferencePicture`: the picture of the
     * session's reference slot. `artgenVariants`: the grid of the run's variants (thumbnails on a checkerboard, the drag source of an image, the
     * verdict mark, the seed with its dice, Use as reference on the picked one); a click is noted in the model and applied in its `EndUpdate`.
     * `artgenSounds`: a row per sound variant (Play / Stop, the waveform that picks it, its seed, length and peak, the dice), noted the same way.
     * `artgenModels`: the list and preview of a run of models (`ArtGenModelSlot`).
     * `artgenSetTab`: the Set tab (`ArtGenSetPanel::DrawSetTab`) with the model's form and player; the model gives the tab's pictures and sound back
     * after a frame that did not draw it.
     */
    class ArtGenPanelSlots {
    public:
        explicit ArtGenPanelSlots(ArtGenPanelModel& model) : _model(model) {}

        /// Registers the slots in the global `PanelSlots`; the handles end with this object
        void Register();

    private:
        void DrawWorkflowInputs();
        void DrawReferencePicture();
        void DrawVariants();
        void DrawSounds();
        void DrawModels();
        void DrawSetTab();

        /// Where an input's value comes from while the preset sets none, said by its tooltips
        struct InputTips {
            const char* own;
            const char* reset;
        };
        static void DrawInputField(ArtGenPresetForm& form, const ArtGenWorkflowInput& input, const InputTips& tips);

        ArtGenPanelModel& _model;
        PanelSlotHandle _workflowInputs;
        PanelSlotHandle _referencePicture;
        PanelSlotHandle _variants;
        PanelSlotHandle _sounds;
        PanelSlotHandle _models;
        PanelSlotHandle _setTab;
    };

}  // namespace BECore
