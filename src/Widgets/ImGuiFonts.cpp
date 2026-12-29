#include "ImGuiFonts.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/FontCheck.h>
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

        /// The bytes of @p file, checked in place: the check may rewrite them, and the parser must get the very bytes it accepted.
        /// @p bytes is empty after an error.
        std::expected<void, String> ReadCheckedFont(const Path& file, Vector<uint8_t>& bytes) {
            auto read = ReadFileBytes(file.View());
            if (!read) {
                return std::unexpected(std::move(read.error()));
            }
            // ImGui's parser follows the offsets of the file without checking them
            const auto checked = CheckFontData(Span<uint8_t>(read->data(), read->size()));
            if (!checked) {
                return std::unexpected(String(checked.error()));
            }
            bytes = std::move(*read);
            return {};
        }

        /// Where the engine keeps the file of @p virtualPath: the lowest layer of the `assets` mount. Empty for a path outside that mount
        Path EngineFontFile(const FileSystem& files, StringView virtualPath) {
            const PoolString assets = MountPoints::assets;
            const StringView mount = assets.ToStringView();
            if (virtualPath.size() <= mount.size() || !virtualPath.starts_with(mount) || virtualPath[mount.size()] != '/') {
                return {};
            }
            const Vector<Path> layers = files.GetMountLayers(assets);
            return layers.empty() ? Path{} : layers.front() / virtualPath.substr(mount.size() + 1);
        }

        bool ReadFontFile(const FileSystem& files, const char* virtualPath, Vector<uint8_t>& bytes) {
            bytes.clear();
            const Path file = files.ResolvePath(virtualPath);
            if (file.Empty()) {
                LOG_ERROR("ImGuiFonts: cannot open '{}'", virtualPath);
                return false;
            }
            const auto read = ReadCheckedFont(file, bytes);
            if (read) {
                return true;
            }
            const Path engineFile = EngineFontFile(files, virtualPath);
            if (engineFile.Empty() || engineFile == file) {
                LOG_ERROR("ImGuiFonts: '{}' is refused: {}", file.View(), read.error());
                return false;
            }
            LOG_WARNING("ImGuiFonts: '{}' is refused: {}; the engine's file of that name is tried", file.View(), read.error());
            if (const auto engine = ReadCheckedFont(engineFile, bytes); !engine) {
                LOG_ERROR("ImGuiFonts: '{}' is refused: {}", engineFile.View(), engine.error());
                return false;
            }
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
        return LoadImGuiFonts(io, buffers, CoreManager::GetFileSystem(), paths);
    }

    ImGuiFonts LoadImGuiFonts(ImGuiIO& io, ImGuiFontBuffers& buffers, const FileSystem& files, const ImGuiFontPaths& paths) {
        BE_PROFILE_SCOPE("LoadImGuiFonts");
        ImGuiFonts fonts;

        const bool hasIcons = ReadFontFile(files, paths.icons, buffers.icons);
        if (ReadFontFile(files, paths.ui, buffers.ui)) {
            fonts.ui = AddTextFont(io, "Inter", buffers.ui, hasIcons ? &buffers.icons : nullptr);
        }

        // The first font of the atlas is the default of the context, which neither of the fonts below must become
        if (!fonts.ui) {
            io.Fonts->AddFontDefault();
        }

        if (ReadFontFile(files, paths.heading, buffers.heading)) {
            fonts.heading = AddTextFont(io, "Inter SemiBold", buffers.heading, hasIcons ? &buffers.icons : nullptr);
        }

        if (ReadFontFile(files, paths.mono, buffers.mono)) {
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
