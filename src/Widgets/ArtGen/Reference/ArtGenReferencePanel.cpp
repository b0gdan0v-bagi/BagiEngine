#include "ArtGenReferencePanel.h"

#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <Widgets/ArtGen/Sets/ArtGenSetPanel.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kPictureSize = 72.0f;
        /// How often the file of the shown picture is looked at, in seconds of `ImGui::GetTime()`
        constexpr double kPictureCheckSeconds = 0.5;

    }  // namespace

    ArtGenReferencePanel::~ArtGenReferencePanel() {
        DropThumbnail();
    }

    void ArtGenReferencePanel::DropThumbnail() {
        if (_texture) {
            CoreManager::GetResourceManager().Evict(StringView(_path.data(), _path.size()));
        }
        _texture = {};
        _path.clear();
        _root.clear();
        _image.clear();
    }

    void ArtGenReferencePanel::SyncThumbnail(const String& appRoot, const String& image) {
        const double now = ImGui::GetTime();
        if (_image == image && _root == appRoot && !_path.empty()) {
            if (now - _checkedAt < kPictureCheckSeconds) {
                return;
            }
            _checkedAt = now;
            const FileInfo info = GetFileInfo(StringView(_path.data(), _path.size())).value_or(FileInfo{});
            if (info.size == _fileSize && info.modifyTimeNs == _fileTimeNs) {
                return;
            }
        }
        DropThumbnail();
        _root = appRoot;
        _image = image;
        _path = ArtGenReferenceFilePath(StringView(appRoot.data(), appRoot.size()), StringView(image.data(), image.size()));
        const FileInfo info = GetFileInfo(StringView(_path.data(), _path.size())).value_or(FileInfo{});
        _fileSize = info.size;
        _fileTimeNs = info.modifyTimeNs;
        _checkedAt = now;
        _texture = CoreManager::GetResourceManager().Load<ITexture>(StringView(_path.data(), _path.size()));
    }

    void ArtGenReferencePanel::DrawLoadedPicture() {
        const auto& palette = GetImGuiPalette();
        ImGui::BeginGroup();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(kPictureSize, kPictureSize));
        ItemTooltip(_path.c_str());
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 corner(origin.x + kPictureSize, origin.y + kPictureSize);
        const ITexture* texture = _texture.Get();
        if (texture != nullptr && texture->GetState() == ResourceState::Loaded) {
            const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture->GetNativeHandle()));
            DrawArtGenChecker(drawList, origin, kPictureSize, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg));
            drawList->AddImage(id, origin, corner);
        } else {
            drawList->AddRectFilled(origin, corner, ImGui::GetColorU32(palette.frameBg));
        }
        ImGui::EndGroup();
    }

    void ArtGenReferencePanel::DrawPicture(ArtGenSession& session) {
        const Optional<ArtGenReference>& slot = session.GetReferenceSlot();
        if (!slot) {
            DropThumbnail();
            return;
        }
        SyncThumbnail(session.GetAppRoot(), slot->image);
        DrawLoadedPicture();
    }

}  // namespace BECore
