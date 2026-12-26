#pragma once

#include <BECore/Model/GltfLodWriter.h>
#include <BECore/Model/ModelData.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/ModelPreview.h>

namespace BECore {

    /**
     * @brief The window of a `.glb`: what the file holds, what of it is not shown, its levels of detail to make and remove, its clips to play and scrub,
     * and the model in the pose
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
        [[nodiscard]] bool TakeFileWritten() override;

        [[nodiscard]] ModelPreview& GetPreview() {
            return _preview;
        }

    private:
        static void DrawSummary(const ModelData& data);
        static void DrawWarnings(const ModelData& data);
        void DrawLevels(const ModelData& data);
        /// Writes @p levels levels of the default numbers into the file, one removing them; @p replace takes levels made elsewhere too
        void MakeLevels(uint32_t levels, bool replace = false);
        void ReadOwnership();
        void DrawClips(const ModelData& data);
        void DrawPlayback(const ModelData& data);
        void DrawPicture();

        ModelPreview _preview;
        const FileSystem& _fileSystem;
        PoolString _path;
        Vector<ModelLevel> _levels;   ///< of the model that is shown; empty: not counted yet
        Vector<String> _lodWarnings;  ///< of the last levels made here
        String _lodRefusal;           ///< why the last button press wrote nothing
        String _locked;               ///< why the file is not the app's to change; empty: it is
        int _levelCount = static_cast<int>(kDefaultModelLodLevels);
        bool _isFileWritten = false;
        bool _hasForeignLods = false;  ///< read with `_levels`
    };

}  // namespace BECore
