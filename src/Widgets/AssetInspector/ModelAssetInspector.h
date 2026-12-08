#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/ModelPreview.h>

namespace BECore {

    /**
     * @brief The window of a `.glb`: what the file holds, what of it is not shown, its clips to play and scrub, and the model in the pose
     *
     * The picture is `ModelPreview`'s, fitted into the window and never above 100%; a left drag on it turns the view. Without 3D the reason stands
     * in its place and the rest works. It plays by the editor's frame time, in the frames that draw it.
     */
    class ModelAssetInspector final : public IAssetInspector {
    public:
        static constexpr auto kId = "modelInspector"_intern;

        explicit ModelAssetInspector(const AssetInspectorContext& context);

        void Draw() override;
        void OnFileChanged() override;

        [[nodiscard]] ModelPreview& GetPreview() {
            return _preview;
        }

    private:
        static void DrawSummary(const ModelData& data);
        static void DrawWarnings(const ModelData& data);
        void DrawClips(const ModelData& data);
        void DrawPlayback(const ModelData& data);
        void DrawPicture();

        ModelPreview _preview;
    };

}  // namespace BECore
