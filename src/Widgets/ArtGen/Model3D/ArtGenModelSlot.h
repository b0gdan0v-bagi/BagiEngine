#pragma once

#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ArtGenPanelModel;
    struct ArtGenVerdict;
    class ModelPreview;
    struct ArtGenRun;

    /**
     * @brief What the Generate panel shows of a run of models: a row per variant and the preview of the picked one (the slot `artgenModels`)
     *
     * A variant's file is read by ImportGlb, the engine's own reader, so a row says what a game would get. The preview draws what was read into
     * a target of its own and is turned by a drag. It is made and dropped in Sync and Drop only, which the panel calls before it draws: the draw
     * data of a frame names the preview's target.
     */
    class ArtGenModelSlot {
    public:
        struct Row {
            String path;   // the variant's file
            String label;  // its seed and counts, or why it has none
            String error;  // the sentence of a file the engine refuses; empty otherwise
            ModelCounts counts;
        };

        ArtGenModelSlot();
        ~ArtGenModelSlot();

        /// Reads the variants @p run has and the rows do not, and makes the preview follow @p picked (a seed of the run, or none)
        void Sync(const ArtGenRun& run, const Optional<int64_t>& picked);

        /// Lets go of the rows and the preview
        void Drop();

        /// ImGui, called in the panel's window: the preview over the rows; a click is noted in @p model. @p verdicts are the variants', in order
        void Draw(ArtGenPanelModel& model, const Vector<ArtGenVerdict>& verdicts);

        [[nodiscard]] const Vector<Row>& GetRows() const {
            return _rows;
        }

        /// The picked model in its preview; null with none picked, or one the engine refuses
        [[nodiscard]] ModelPreview* GetPreview() {
            return _preview.get();
        }

        /// Why the last Draw showed no picture; empty when it did
        [[nodiscard]] StringView GetPreviewProblem() const {
            return _problem;
        }

    private:
        void SyncRows(const ArtGenRun& run);
        void SyncPreview(const ArtGenRun& run, const Optional<int64_t>& picked);
        void DrawPreview();

        Vector<Row> _rows;
        UniquePtr<ModelPreview> _preview;
        String _previewPath;  // the variant the preview was made of, also when it could not be
        String _problem;
    };

}  // namespace BECore
