#include "FontAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <cfloat>
#include <cmath>
#include <imgui.h>

namespace BECore {

    namespace {

        struct SampleSize {
            const char* name;
            float size;  // the em square in ImGui units
        };

        constexpr Array<SampleSize, FontAssetInspector::kSampleCount> kSampleSizes = {{{"Small", 12.0f}, {"Body", 18.0f}, {"Heading", 32.0f}, {"Display", 56.0f}}};

        constexpr char kDefaultText[] = "The quick brown fox jumps over the lazy dog\n"
                                        "Съешь же ещё этих мягких французских булок\n"
                                        "0123456789 .,:;!?()%&@#";

        constexpr float kFieldHeightEm = 5.0f;
        /// The samples keep this much height in a window whose common part leaves them less
        constexpr float kSamplesHeightEm = 16.0f;

    }  // namespace

    FontAssetInspector::FontAssetInspector(const AssetInspectorContext& context) : _path(context.path) {
        static_assert(sizeof(kDefaultText) <= kTextCapacity);
        eastl::copy_n(kDefaultText, sizeof(kDefaultText), _text.begin());
        Subscribe<RenderEvents::DeviceResetEvent, &FontAssetInspector::OnDeviceReset>(this);
    }

    FontAssetInspector::~FontAssetInspector() {
        ReleaseAtlases();
    }

    void FontAssetInspector::OnFileChanged() {
        ReleaseAtlases();
        _font.Reset();
        _family.clear();
        _loaded = false;
    }

    void FontAssetInspector::OnDeviceReset(const RenderEvents::DeviceResetEvent& event) {
        // A page is a texture made from pixels, which the renderer cannot make again; a reset of the render targets alone leaves it
        if (!event.targetsOnly) {
            ReleaseAtlases();
        }
    }

    const IntrusivePtr<Font>& FontAssetInspector::GetFont() {
        if (!_loaded) {
            _loaded = true;
            const auto handle = CoreManager::GetResourceManager().Load<Font>(_path.ToStringView());
            if (handle && handle->GetState() == ResourceState::Loaded) {
                _font = IntrusivePtr<Font>(handle.Get());
                _family = _font->GetFamilyName();
            }
        }
        return _font;
    }

    void FontAssetInspector::ReleaseAtlases() {
        if (!_atlases.empty()) {
            // A frame in flight may still read a page
            const auto& renderer = CoreManager::GetRenderer();
            if (renderer && renderer->GetId() == _rendererId) {
                renderer->WaitIdle();
            }
            for (Sample& sample : _samples) {
                sample.atlas = nullptr;
            }
            _atlases.clear();
        }
        _rendererId = 0;
        _stale = true;
    }

    FontAtlas& FontAssetInspector::GetAtlas(int pixelSize) {
        for (const IntrusivePtr<FontAtlas>& atlas : _atlases) {
            if (atlas->GetPixelSize() == pixelSize) {
                return *atlas;
            }
        }
        _atlases.push_back(New<FontAtlas>(_font, pixelSize, CoreManager::GetFontAtlasLibrary().GetSettings().pageSize));
        return *_atlases.back();
    }

    void FontAssetInspector::Build(IRenderer& renderer, float density) {
        for (size_t i = 0; i < kSampleCount; ++i) {
            Sample& sample = _samples[i];
            const int pixelSize = FontAtlasLibrary::QuantizeSize(kSampleSizes[i].size * density);
            TextLayoutOptions options;
            options.fontSize = static_cast<float>(pixelSize);
            options.wrap = false;
            TextLayout::Layout(*_font, StringView(_text.data()), options, sample.layout);
            sample.atlas = &GetAtlas(pixelSize);
            _glyphs.clear();
            for (const PositionedGlyph& positioned : sample.layout.glyphs) {
                _glyphs.push_back(positioned.glyph);
            }
            // A page that cannot be made is logged by the atlas, and its glyphs stay blank
            sample.atlas->Prepare(renderer, Span<const uint32_t>(_glyphs.data(), _glyphs.size()));
        }
        _density = density;
        _stale = false;
        ++_buildCount;
    }

    void FontAssetInspector::Draw() {
        if (!GetFont()) {
            DrawAssetWarning("The font could not be loaded; the log says why");
            return;
        }
        ImGui::Text("Family: %s", _family.empty() ? "unnamed" : _family.c_str());
        const float em = ImGui::GetFontSize();
        if (ImGui::InputTextMultiline("##sample", _text.data(), _text.size(), ImVec2(-FLT_MIN, em * kFieldHeightEm))) {
            _stale = true;
        }
        IRenderer* const renderer = CoreManager::GetRenderer().Get();
        if (renderer == nullptr) {
            ReleaseAtlases();
            return;
        }
        if (renderer->GetId() != _rendererId) {
            ReleaseAtlases();
            _rendererId = renderer->GetId();
        }
        // The text is rasterized in output pixels, as a game's is
        const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
        const float density = scale > 0.0f ? scale : 1.0f;
        if (_stale || density != _density) {
            Build(*renderer, density);
        }
        const ImVec2 area(0.0f, eastl::max(ImGui::GetContentRegionAvail().y, em * kSamplesHeightEm));
        if (ImGui::BeginChild("samples", area, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
            for (size_t i = 0; i < kSampleCount; ++i) {
                ImGui::TextDisabled("%s, %.0f", kSampleSizes[i].name, kSampleSizes[i].size);
                DrawSample(_samples[i], density);
            }
        }
        ImGui::EndChild();
    }

    void FontAssetInspector::DrawSample(const Sample& sample, float density) {
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        for (const PositionedGlyph& positioned : sample.layout.glyphs) {
            const AtlasGlyph* const glyph = sample.atlas->Find(positioned.glyph);
            const ITexture* const page = glyph != nullptr ? sample.atlas->GetPage(glyph->page) : nullptr;
            if (page == nullptr) {
                continue;  // a glyph with no ink, or without a picture
            }
            // On a whole output pixel, so the picture is drawn 1:1, as TextRenderer does
            const ImVec2 min(std::round(origin.x * density + positioned.x + glyph->offsetX) / density, std::round(origin.y * density + positioned.y + glyph->offsetY) / density);
            const ImVec2 max(min.x + glyph->source.w / density, min.y + glyph->source.h / density);
            const ImVec2 uvMin(glyph->source.x / page->GetWidth(), glyph->source.y / page->GetHeight());
            const ImVec2 uvMax((glyph->source.x + glyph->source.w) / page->GetWidth(), (glyph->source.y + glyph->source.h) / page->GetHeight());
            drawList->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(page->GetNativeHandle())), min, max, uvMin, uvMax, color);
        }
        ImGui::Dummy(ImVec2(sample.layout.width / density, sample.layout.height / density));
    }

}  // namespace BECore
