#include "SpriteLibrarySlots.h"

#include <BECore/Resource/TextureLibrary.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>
#include <Widgets/TextureEditor/SpriteTextureCache.h>

namespace BECore {

    namespace {

        constexpr StringView kListSlotName = "spriteList";
        constexpr StringView kTextureSlotName = "spriteTexture";
        constexpr StringView kPreviewSlotName = "spritePreview";
        constexpr StringView kAtlasPreviewSlotName = "spriteAtlasPreview";

        /// The room of the texture's picker and path in em
        constexpr float kTextureWidthEm = 21.4f;
        /// The longest side of the preview in screen pixels; a smaller texture is drawn at its own size and a narrower window shrinks it to its width
        constexpr float kPreviewMaxSize = 400.0f;
        constexpr float kRectThickness = 2.0f;
        constexpr float kDragFillAlpha = 0.3f;

    }  // namespace

    void SpriteLibrarySlots::Register() {
        PanelSlots& slots = PanelSlots::GetInstance();
        // The closures keep `this` only: they are called inside the frame and the handles end with this object
        _listSlot = slots.Register(kListSlotName, [this] { DrawList(); });
        _textureSlot = slots.Register(kTextureSlotName, [this] { DrawTexture(); });
        _previewSlot = slots.Register(kPreviewSlotName, [this] { DrawPreview(); });
        _atlasPreviewSlot = slots.Register(kAtlasPreviewSlotName, [this] { DrawAtlasPreview(); });
    }

    void SpriteLibrarySlots::DrawList() {
        _model.GetTextureCache().Trim();
        SpriteLibraryPanel& list = _model.GetLibraryPanel();
        const int clicked = list.Render(_model.GetLibrary(), _model.GetPicture(), _model.GetSelectedIndex(), _model.GetTextureCache());
        if (clicked >= 0) {
            _model.NoteListClick(clicked);
        }
        if (const Optional<SpriteLibraryDrop> drop = list.TakeDrop()) {
            _model.NoteDrop(*drop);
        }
    }

    void SpriteLibrarySlots::DrawTexture() {
        const SpriteEntry* entry = _model.GetSelected();
        if (entry == nullptr) {
            return;
        }
        const float width = eastl::min(ImGui::GetFontSize() * kTextureWidthEm, ImGui::GetContentRegionAvail().x);
        // A packed sprite's texture is its atlas: it waits for Unpack
        ImGui::BeginDisabled(IsPackedSprite(*entry));
        if (const Optional<PoolString> picked = DrawAssetPicker("sprite_library_texture_pick", AssetKind::Texture, entry->texturePath.ToStringView())) {
            _model.NoteTexture(*picked);
        }
        ContinueFieldAfterPicker(width);
        DrawPickedValue("##sprite_library_texture", entry->texturePath.ToStringView());
        ImGui::EndDisabled();
    }

    void SpriteLibrarySlots::DrawPreview() {
        // The atlas picture's slot is hidden once the press's commit leaves the selection with no group; this one is drawn for any selection
        NoteAtlasClick();
        const SpriteEntry* entry = _model.GetSelected();
        if (entry == nullptr || entry->texturePath.Empty()) {
            _model.NoteSheet({}, 0, 0);
            return;
        }
        const ITexture* const texture = _model.GetTextureCache().Get(entry->texturePath);
        // A drag is in the pixels of one picture: another path, or the same file loaded again, ends it
        const uint64_t stamp = _model.GetTextureCache().GetLoadStamp(entry->texturePath);
        if (entry->texturePath != _previewPath || stamp != _previewStamp) {
            _previewPath = entry->texturePath;
            _previewStamp = stamp;
            _drag.Cancel();
        }
        if (texture == nullptr) {
            _model.NoteSheet({}, 0, 0);
            return;
        }

        const float textureWidth = texture->GetWidth();
        const float textureHeight = texture->GetHeight();
        const float room = eastl::max(1.0f, eastl::min(kPreviewMaxSize, ImGui::GetContentRegionAvail().x));
        const FitSize fit = FitInside(textureWidth, textureHeight, room, kPreviewMaxSize, false);
        if (fit.w <= 0.0f || fit.h <= 0.0f) {
            _model.NoteSheet({}, 0, 0);
            return;
        }
        const float displayWidth = fit.w;
        const float displayHeight = fit.h;
        _model.NoteSheet(entry->texturePath, static_cast<int>(textureWidth), static_cast<int>(textureHeight));
        _imageScaleX = textureWidth / displayWidth;
        _imageScaleY = textureHeight / displayHeight;
        const bool packed = IsPackedSprite(*entry);

        ImGui::TextUnformatted("Texture Preview:");
        // An active item takes the mouse, so the window is not dragged while selecting
        ImGui::InvisibleButton("##tex_preview_drag", ImVec2(displayWidth, displayHeight));
        _imageOrigin = ImGui::GetItemRectMin();
        const ImVec2 imageMax(_imageOrigin.x + displayWidth, _imageOrigin.y + displayHeight);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImTextureID textureId = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture->GetNativeHandle()));
        drawList->AddImage(textureId, _imageOrigin, imageMax, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
        if (!packed && _model.GetView().slice.open) {
            _model.GetSlicePanel().DrawOverlay(drawList, entry->texturePath, _imageOrigin, _imageScaleX, _imageScaleY);
        }

        const Rect& rect = entry->srcRect;
        if (!rect.IsEmpty()) {
            const ImVec2 rectMin(_imageOrigin.x + rect.x / _imageScaleX, _imageOrigin.y + rect.y / _imageScaleY);
            const ImVec2 rectMax(rectMin.x + rect.w / _imageScaleX, rectMin.y + rect.h / _imageScaleY);
            drawList->AddRect(rectMin, rectMax, ImGui::GetColorU32(GetImGuiPalette().accent), 0.0f, 0, kRectThickness);
        }

        // A packed sprite's rect points into its atlas: it waits for Unpack
        if (packed) {
            _drag.Cancel();
            return;
        }
        DrawDrag(*drawList, textureWidth, textureHeight);
        ImGui::TextWrapped("Click and drag on the texture to select the sprite area.");
    }

    void SpriteLibrarySlots::DrawAtlasPreview() {
        const SpriteEntry* entry = _model.GetSelected();
        if (entry == nullptr || !entry->atlas.has_value() || entry->atlas->name.Empty()) {
            return;
        }
        _model.GetAtlasPreviewPanel().DrawBody(_model.GetLibrary(), entry->atlas->name, _model.GetView().preview.mode, _model.GetAtlasSettings(), _model.GetTextureCache());
        NoteAtlasClick();
    }

    void SpriteLibrarySlots::NoteAtlasClick() {
        const PoolString clicked = _model.GetAtlasPreviewPanel().TakeClicked();
        if (!clicked.Empty()) {
            _model.NotePreviewClick(clicked);
        }
    }

    void SpriteLibrarySlots::DrawDrag(ImDrawList& drawList, float textureWidth, float textureHeight) {
        const ImVec2 mouse = ImGui::GetMousePos();
        const Vec2 point(mouse.x - _imageOrigin.x, mouse.y - _imageOrigin.y);
        if (ImGui::IsItemActivated()) {
            _drag.Press(point, Vec2(_imageScaleX, _imageScaleY), Vec2(textureWidth, textureHeight));
        }
        // The item's state and not the mouse button's: a later click on something else holds and releases the button too
        const bool released = ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
        _drag.SetButton(ImGui::IsItemActive(), released);
        if (!_drag.IsPressed()) {
            return;
        }
        // A pointer ImGui has no position for is no move of it: the drag keeps its last point
        if (ImGui::IsMousePosValid()) {
            _drag.Move(point, ImGui::GetIO().MouseDragThreshold);
        }

        if (const Optional<Rect> rect = _drag.GetRect()) {
            const ImVec2 screenMin(_imageOrigin.x + rect->x / _imageScaleX, _imageOrigin.y + rect->y / _imageScaleY);
            const ImVec2 screenMax(screenMin.x + rect->w / _imageScaleX, screenMin.y + rect->h / _imageScaleY);
            const ImVec4& accent = GetImGuiPalette().accent;
            drawList.AddRectFilled(screenMin, screenMax, ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, kDragFillAlpha)));
            drawList.AddRect(screenMin, screenMax, ImGui::GetColorU32(accent), 0.0f, 0, kRectThickness);
        }

        if (released) {
            if (const Optional<Rect> rect = _drag.Release()) {
                _model.NoteDraggedRect(*rect);
            }
        }
    }

}  // namespace BECore
