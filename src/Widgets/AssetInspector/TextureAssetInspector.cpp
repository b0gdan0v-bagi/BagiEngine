#include "TextureAssetInspector.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsText.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetBrowser/LoadedTerrains.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteLibraryPanel.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // Sizes in em, so the view follows the font scale
        constexpr float kPictureHeightEm = 16.0f;
        constexpr float kCheckerCellEm = 0.75f;
        constexpr float kHalf = 0.5f;
        constexpr int kSpriteColumns = 3;

        void DrawText(PoolString text) {
            const StringView view = text.ToStringView();
            ImGui::TextUnformatted(view.data(), view.data() + view.size());
        }

        void DrawSprite(const SpriteEntry& sprite, const Rect& rect, bool packed) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            DrawText(sprite.name);
            ImGui::TableNextColumn();
            if (rect.IsEmpty()) {
                ImGui::TextUnformatted("whole picture");
            } else {
                ImGui::Text("%g, %g, %g x %g", rect.x, rect.y, rect.w, rect.h);
            }
            ImGui::TableNextColumn();
            if (sprite.atlas) {
                ImGui::Text("%s%s", sprite.atlas->name.CStr(), packed ? " (packed)" : "");
            } else {
                ImGui::TextDisabled("none");
            }
        }

    }  // namespace

    void ForEachSpriteOfTexture(const TextureLibrary& library, PoolString path, FunctionRef<void(const SpriteEntry& sprite, const Rect& rect, bool packed)> visit) {
        for (const SpriteEntry& sprite : library.GetAll()) {
            if (sprite.texturePath == path) {
                visit(sprite, sprite.srcRect, false);
            } else if (sprite.atlas && sprite.atlas->source && sprite.atlas->source->texturePath == path) {
                visit(sprite, sprite.atlas->source->rect, true);
            }
        }
    }

    TextureAssetInspector::TextureAssetInspector(const AssetInspectorContext& context) : _path(context.path), _fileSystem(context.fileSystem), _host(context.host) {
        ReadFile();
    }

    TextureAssetInspector::~TextureAssetInspector() {
        // Waits for the renderer when the cache has dropped the picture and this handle is what keeps it
        _textures.Clear();
    }

    void TextureAssetInspector::OnFileChanged() {
        // A picture that loaded follows the file by itself (reloaded in place or evicted); one that failed has to be forgotten
        _textures.ForgetFailed();
        ReadFile();
    }

    void TextureAssetInspector::ReadFile() {
        const Path file = AbsoluteNormalPath(_fileSystem.ResolvePath(_path.ToStringView()));
        const Optional<FileInfo> info = GetFileInfo(file.View());
        _fileSize = info ? FormatBytes(info->size) : String();
        _isHeightMapPicture = IsHeightMapPicture(file.View());
    }

    void TextureAssetInspector::MakeHeightMap() {
        AssetImportRequest request;
        request.source = String(AbsoluteNormalPath(_fileSystem.ResolvePath(_path.ToStringView())).View());
        request.heightMap = true;
        // The request names no sprite, so no library is saved
        const auto save = [] { return false; };
        const auto evict = [this](StringView written) { _host.Evict(written); };
        const std::expected<AssetImported, AssetImportError> made = ImportAsset(_fileSystem, request, AssetImportServices{nullptr, save, evict, ReloadLoadedTerrains});
        _isHeightMapRefused = !made;
        _heightMapNote = made ? Format("Made '{}'", made->path) : made.error().message;
        if (made) {
            _host.AssetFilesChanged();
        }
    }

    void TextureAssetInspector::DrawHeightMapButton() {
        if (_isHeightMapPicture && IconTextButton(ICON_LC_MOUNTAIN, "Make height map", "Import this 16-bit grayscale picture as a .r16 in assets/terrain")) {
            MakeHeightMap();
        }
        if (_heightMapNote.empty()) {
            return;
        }
        if (_isHeightMapRefused) {
            DrawAssetWarning(_heightMapNote);
        } else {
            ImGui::TextWrapped("%s", _heightMapNote.c_str());
        }
    }

    void TextureAssetInspector::Draw() {
        const ITexture* const texture = _textures.Get(_path);
        if (texture != nullptr) {
            ImGui::Text("Pixels: %.0f x %.0f", texture->GetWidth(), texture->GetHeight());
        }
        ImGui::Text("On disk: %s", _fileSize.empty() ? "unknown" : _fileSize.c_str());
        if (texture != nullptr) {
            DrawPicture(*texture);
        } else {
            DrawAssetWarning("The picture could not be loaded; the log says why");
        }
        DrawHeightMapButton();
        ImGui::SeparatorText("Sprites on this picture");
        DrawSprites();
    }

    void TextureAssetInspector::DrawPicture(const ITexture& texture) {
        const float em = ImGui::GetFontSize();
        const float width = ImGui::GetContentRegionAvail().x;
        const FitSize fit = FitInside(texture.GetWidth(), texture.GetHeight(), width, em * kPictureHeightEm, true);
        if (fit.w <= 0.0f || fit.h <= 0.0f) {
            return;
        }
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 min(origin.x + (width - fit.w) * kHalf, origin.y);
        const ImVec2 max(min.x + fit.w, min.y + fit.h);
        ImGui::Dummy(ImVec2(width, fit.h));
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        const ImGuiPalette& palette = GetImGuiPalette();
        DrawCheckerRect(drawList, min, max, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg), em * kCheckerCellEm);
        drawList->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture.GetNativeHandle())), min, max);
    }

    void TextureAssetInspector::DrawSprites() const {
        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        bool any = false;
        ForEachSpriteOfTexture(library, _path, [&any](const SpriteEntry&, const Rect&, bool) { any = true; });
        if (!any) {
            ImGui::TextDisabled("No sprite of the Sprite Library uses it");
            return;
        }
        if (!ImGui::BeginTable("sprites", kSpriteColumns, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp)) {
            return;
        }
        ImGui::TableSetupColumn("Sprite");
        ImGui::TableSetupColumn("Rect");
        ImGui::TableSetupColumn("Atlas group");
        ImGui::TableHeadersRow();
        ForEachSpriteOfTexture(library, _path, DrawSprite);
        ImGui::EndTable();
    }

}  // namespace BECore
