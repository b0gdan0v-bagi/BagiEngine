#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontAtlas.h>
#include <BECore/Text/TextLayout.h>
#include <BECore/Types/Types.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IRenderer;

    /**
     * @brief The window of a font: its family and a sample text the person can change, at a few sizes, drawn as the game draws text
     *
     * The glyph atlases are the inspector's own, not `FontAtlasLibrary`'s, which keeps one until the renderer goes: here a closed window and a changed
     * file free their pages. The sample is laid out and prepared again only when the text, the font, the renderer or its pixel density changed.
     */
    class FontAssetInspector final : public IAssetInspector, public SubscriptionHolder {
    public:
        static constexpr auto kId = "fontInspector"_intern;
        /// How many sizes the sample is shown at
        static constexpr size_t kSampleCount = 4;

        explicit FontAssetInspector(const AssetInspectorContext& context);
        ~FontAssetInspector() override;
        FontAssetInspector(const FontAssetInspector&) = delete;
        FontAssetInspector& operator=(const FontAssetInspector&) = delete;

        void Draw() override;
        void OnFileChanged() override;

        /// How many times the sample was laid out and its glyphs prepared
        [[nodiscard]] uint32_t GetBuildCount() const {
            return _buildCount;
        }

    private:
        static constexpr size_t kTextCapacity = 1024;

        struct Sample {
            FontAtlas* atlas = nullptr;  // one of `_atlases`
            TextLayoutResult layout;     // in output pixels
        };

        /// The font, loaded once until the file changes; null for one that does not load
        const IntrusivePtr<Font>& GetFont();
        void Build(IRenderer& renderer, float density);
        FontAtlas& GetAtlas(int pixelSize);
        static void DrawSample(const Sample& sample, float density);
        /// Waits for the renderer the pages were made for, then frees them
        void ReleaseAtlases();
        void OnDeviceReset(const RenderEvents::DeviceResetEvent& event);

        PoolString _path;
        IntrusivePtr<Font> _font;
        String _family;
        Array<char, kTextCapacity> _text{};
        Array<Sample, kSampleCount> _samples;
        Vector<IntrusivePtr<FontAtlas>> _atlases;  // one per pixel size asked of this font and renderer
        Vector<uint32_t> _glyphs;                  // what an atlas is asked to prepare, kept for its capacity
        uint64_t _rendererId = 0;                  // of the renderer the pages are made for; 0: none
        float _density = 0.0f;                     // output pixels per ImGui unit of the built samples
        uint32_t _buildCount = 0;
        bool _loaded = false;  // a load was tried since the last change of the file
        bool _stale = true;    // the samples are to be built
    };

}  // namespace BECore
