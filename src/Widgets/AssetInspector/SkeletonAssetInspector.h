#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/SkeletonPreview.h>

namespace BECore {

    /**
     * @brief The window of a `.skeleton.xml`: what the file holds, the sprites the library lacks, its clips to play and scrub, its skins to switch
     * and the skeleton in the pose
     *
     * The picture is `SkeletonPreview`'s, fitted into the window and never above 100%. It plays by the editor's frame time, in the frames that
     * draw the window.
     */
    class SkeletonAssetInspector final : public IAssetInspector {
    public:
        static constexpr auto kId = "skeletonInspector"_intern;

        explicit SkeletonAssetInspector(const AssetInspectorContext& context);

        void Draw() override;
        void OnFileChanged() override;

        [[nodiscard]] SkeletonPreview& GetPreview() {
            return _preview;
        }

    private:
        static void DrawSummary(const SkeletonData& data, Optional<uint32_t> clip);
        void DrawWarnings();
        void DrawClips(const SkeletonData& data);
        void DrawPlayback(const SkeletonData& data);
        void DrawSkins(const SkeletonData& data);
        void DrawEvents();
        void DrawPicture(const IRenderTarget* target);

        SkeletonPreview _preview;
    };

}  // namespace BECore
