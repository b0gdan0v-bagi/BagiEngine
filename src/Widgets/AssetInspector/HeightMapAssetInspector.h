#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/HeightMapModel.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The window of a `.r16`: the heights as a picture, the operations of `terrain_edit` with Apply and Undo, and the painting of a weight map
     *
     * All it does is `HeightMapModel`'s. An Apply writes the file at once, so the window never holds an unsaved edit.
     */
    class HeightMapAssetInspector final : public IAssetInspector, public SubscriptionHolder {
    public:
        static constexpr auto kId = "heightMapInspector"_intern;

        explicit HeightMapAssetInspector(const AssetInspectorContext& context);
        ~HeightMapAssetInspector() override;
        HeightMapAssetInspector(const HeightMapAssetInspector&) = delete;
        HeightMapAssetInspector& operator=(const HeightMapAssetInspector&) = delete;

        void Draw() override;
        void OnFileChanged() override;
        [[nodiscard]] bool TakeFileWritten() override;

        [[nodiscard]] HeightMapModel& GetModel() {
            return _model;
        }

    private:
        void DrawPicture();
        void DrawTile();
        void DrawOperation();
        void DrawRoadPoints();
        void DrawPaint();
        void DrawRules();
        /// Asks before an existing file is painted over
        void DrawReplaceQuestion();
        void Paint(bool replace);
        /// Waits for the renderer the picture was made for, then lets it go
        void ReleasePicture();
        void OnDeviceReset(const RenderEvents::DeviceResetEvent& event);

        AssetInspectorHost& _host;
        HeightMapModel _model;
        IntrusivePtr<ITexture> _picture;
        uint64_t _rendererId = 0;       // of the renderer `_picture` was asked of
        uint32_t _pictureRevision = 0;  // of the model when `_picture` was asked; 0: not yet
        bool _wrote = false;
        bool _askReplace = false;
    };

}  // namespace BECore
