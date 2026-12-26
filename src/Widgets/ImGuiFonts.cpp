#include "ImGuiFonts.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <Widgets/Icons/IconsLucide.h>
#include <cmath>
#include <imgui.h>

namespace BECore {

    namespace {

        /// The Lucide range of the header, zero-terminated; ImGui reads it while the font lives
        const ImWchar kIconGlyphRanges[] = {ICON_MIN_LC, ICON_MAX_16_LC, 0};

        /// The same span, kept out of Inter. Inter has glyphs of its own in the private use area, on codepoints of Lucide, and
        /// ImGui 1.92 does not filter a source by GlyphRanges: the first source that has a codepoint wins, and Inter is first.
        /// ImGui copies the list at AddFont.
        const ImWchar kTextExcludedGlyphRanges[] = {ICON_MIN_LC, ICON_MAX_LC, 0};

        class ActiveImGuiFonts : public Singleton<ActiveImGuiFonts> {
        public:
            ImGuiFonts fonts;
        };

        bool ReadFontFile(const char* virtualPath, Vector<uint8_t>& bytes) {
            bytes.clear();
            const auto realPath = CoreManager::GetFileSystem().ResolvePath(virtualPath);
            if (realPath.Empty()) {
                LOG_ERROR("ImGuiFonts: cannot open '{}'", virtualPath);
                return false;
            }
            auto read = ReadFileBytes(realPath);
            if (!read || read->empty()) {
                LOG_ERROR("ImGuiFonts: cannot read '{}'", virtualPath);
                return false;
            }
            bytes = std::move(*read);
            return true;
        }

        /// The buffers stay with the caller: the sources do not own them
        ImFontConfig MakeSourceConfig(const char* name) {
            ImFontConfig config;
            config.FontDataOwnedByAtlas = false;
            snprintf(config.Name, sizeof(config.Name), "%s", name);
            return config;
        }

        ImFont* AddFontSource(ImGuiIO& io, Vector<uint8_t>& bytes, float size, const ImFontConfig& config, const ImWchar* ranges) {
            return io.Fonts->AddFontFromMemoryTTF(bytes.data(), static_cast<int>(bytes.size()), size, &config, ranges);
        }

        /// An Inter weight with Lucide merged into the same font (a label can hold a glyph and a word); no icons for a null @p icons
        ImFont* AddTextFont(ImGuiIO& io, const char* name, Vector<uint8_t>& text, Vector<uint8_t>* icons) {
            ImFontConfig textConfig = MakeSourceConfig(name);
            textConfig.GlyphExcludeRanges = kTextExcludedGlyphRanges;
            ImFont* const font = AddFontSource(io, text, kUiFontSize, textConfig, io.Fonts->GetGlyphRangesCyrillic());

            if (font && icons) {
                ImFontConfig iconConfig = MakeSourceConfig("Lucide");
                iconConfig.MergeMode = true;
                iconConfig.ExtraSizeScale = kIconFontSize / kUiFontSize;
                iconConfig.GlyphMinAdvanceX = kIconFontSize;
                // A whole advance at every size: a button rounds the text's width up and would set the icon off its middle
                iconConfig.PixelSnapH = true;
                iconConfig.GlyphOffset.y = kIconGlyphOffsetY;
                AddFontSource(io, *icons, kUiFontSize, iconConfig, kIconGlyphRanges);
            }
            return font;
        }

    }  // namespace

    float FontScaleFor(float displayScale, float pixelDensity) {
        if (!std::isfinite(displayScale) || !std::isfinite(pixelDensity) || displayScale <= 0.0f || pixelDensity <= 0.0f) {
            return 1.0f;
        }
        const float scale = displayScale / pixelDensity;
        return std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
    }

    ImGuiFonts LoadImGuiFonts(ImGuiIO& io, ImGuiFontBuffers& buffers, const ImGuiFontPaths& paths) {
        BE_PROFILE_SCOPE("LoadImGuiFonts");
        ImGuiFonts fonts;

        const bool hasIcons = ReadFontFile(paths.icons, buffers.icons);
        if (ReadFontFile(paths.ui, buffers.ui)) {
            fonts.ui = AddTextFont(io, "Inter", buffers.ui, hasIcons ? &buffers.icons : nullptr);
        }

        // The first font of the atlas is the default of the context, which neither of the fonts below must become
        if (!fonts.ui) {
            io.Fonts->AddFontDefault();
        }

        if (ReadFontFile(paths.heading, buffers.heading)) {
            fonts.heading = AddTextFont(io, "Inter SemiBold", buffers.heading, hasIcons ? &buffers.icons : nullptr);
        }

        if (ReadFontFile(paths.mono, buffers.mono)) {
            const ImFontConfig monoConfig = MakeSourceConfig("JetBrains Mono");
            fonts.mono = AddFontSource(io, buffers.mono, kMonoFontSize, monoConfig, io.Fonts->GetGlyphRangesCyrillic());
        }
        return fonts;
    }

    const ImGuiFonts& GetImGuiFonts() {
        return ActiveImGuiFonts::GetInstance().fonts;
    }

    void SetActiveImGuiFonts(const ImGuiFonts& fonts) {
        ActiveImGuiFonts::GetInstance().fonts = fonts;
    }

    ScopedMonoFont::ScopedMonoFont() : ScopedMonoFont(GetImGuiFonts().mono) {}

    ScopedMonoFont::ScopedMonoFont(ImFont* mono) {
        if (mono) {
            ImGui::PushFont(mono, kMonoFontSize);
            _pushed = true;
        }
    }

    ScopedMonoFont::~ScopedMonoFont() {
        if (_pushed) {
            ImGui::PopFont();
        }
    }

    ScopedHeadingFont::ScopedHeadingFont() {
        if (ImFont* const heading = GetImGuiFonts().heading) {
            // A size of 0 keeps the current one
            ImGui::PushFont(heading, 0.0f);
            _pushed = true;
        }
    }

    ScopedHeadingFont::~ScopedHeadingFont() {
        if (_pushed) {
            ImGui::PopFont();
        }
    }

}  // namespace BECore
