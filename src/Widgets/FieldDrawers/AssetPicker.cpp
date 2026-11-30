#include "AssetPicker.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetKindIcon.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteLibraryPanel.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>
#include <Widgets/TextureEditor/SpriteTextureCache.h>
#include <cfloat>
#include <cstdio>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr const char* kPopupId = "##picker";
        constexpr const char* kNoneLabel = "##picker_none";
        constexpr StringView kNoneText = "(none)";

        // Sizes in em, so a picker follows the font scale
        constexpr float kListWidthEm = 30.0f;
        constexpr float kListHeightEm = 20.0f;
        constexpr float kRowPictureEm = 2.5f;
        constexpr float kPreviewEm = 12.0f;
        constexpr float kCheckerCellEm = 0.6f;
        /// An icon's share of the square it stands in for a picture
        constexpr float kIconShare = 0.6f;
        constexpr float kHalf = 0.5f;

        constexpr size_t kSearchSize = 128;
        /// A longer path or name is cut in the row's ImGui label only
        constexpr size_t kRowLabelSize = 512;
        /// A longer value is cut where it is shown only
        constexpr size_t kShownValueSize = 512;

        void DrawIcon(ImDrawList& drawList, const char* icon, const ImVec4& color, ImVec2 min, float side) {
            ImFont* font = ImGui::GetFont();
            const float size = side * kIconShare;
            const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, icon);
            const ImVec2 at(min.x + (side - extent.x) * kHalf, min.y + (side - extent.y) * kHalf);
            drawList.AddText(font, size, at, ImGui::GetColorU32(color), icon);
        }

        /// The rect @p srcRect of @p texture (empty: all of it) fitted into the square at @p min; a warning icon for a null texture, which did not load
        void DrawTexturePicture(ImDrawList& drawList, const ITexture* texture, const Rect& srcRect, ImVec2 min, float side) {
            const ImGuiPalette& palette = GetImGuiPalette();
            if (texture == nullptr) {
                DrawIcon(drawList, ICON_LC_IMAGE_OFF, palette.warning, min, side);
                return;
            }
            const ImVec2 max(min.x + side, min.y + side);
            DrawCheckerRect(&drawList, min, max, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg), ImGui::GetFontSize() * kCheckerCellEm);
            const ThumbnailUv uv = ComputeThumbnailUv(srcRect, texture->GetWidth(), texture->GetHeight());
            const FitSize fit = FitInside((uv.u1 - uv.u0) * texture->GetWidth(), (uv.v1 - uv.v0) * texture->GetHeight(), side, side, true);
            if (fit.w <= 0.0f || fit.h <= 0.0f) {
                return;
            }
            const ImVec2 imageMin(min.x + (side - fit.w) * kHalf, min.y + (side - fit.h) * kHalf);
            const ImVec2 imageMax(imageMin.x + fit.w, imageMin.y + fit.h);
            const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture->GetNativeHandle()));
            drawList.AddImage(id, imageMin, imageMax, ImVec2(uv.u0, uv.v0), ImVec2(uv.u1, uv.v1));
        }

        /// A row as tall as its picture, with the picture and @p text. Only a row in view calls @p drawPicture, so only it loads a texture
        bool DrawRow(const char* label, bool selected, StringView text, FunctionRef<void(ImVec2 min, float side)> drawPicture) {
            const float side = ImGui::GetFontSize() * kRowPictureEm;
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::Selectable(label, selected, ImGuiSelectableFlags_None, ImVec2(0.0f, side));
            if (ImGui::IsItemVisible()) {
                drawPicture(origin, side);
                const ImVec2 at(origin.x + side + ImGui::GetStyle().ItemSpacing.x, origin.y + (side - ImGui::GetTextLineHeight()) * kHalf);
                ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), text.data(), text.data() + text.size());
            }
            return clicked;
        }

        /**
         * @brief What an open list and a hovered button hold: the listed files and the loaded textures
         *
         * One for the ImGui context that draws pickers, which owns it through two hooks: a frame that starts releases what the frame before it did not
         * draw, and the context's end releases the rest, so no texture outlives the editor's context (and with it the renderer).
         */
        class PickerSession {
        public:
            /// The session of the current context, made at the first call
            static PickerSession& Get() {
                ImGuiContext& context = *ImGui::GetCurrentContext();
                UniquePtr<PickerSession>& slot = Slot();
                if (!slot || &slot->_context != &context) {
                    slot = MakeUnique<PickerSession>(context);
                }
                return *slot;
            }

            explicit PickerSession(ImGuiContext& context) : _context(context) {
                ImGuiContextHook hook;
                hook.UserData = this;
                hook.Type = ImGuiContextHookType_NewFramePre;
                hook.Callback = [](ImGuiContext* ended, ImGuiContextHook* self) {
                    // The frame count moves after this hook: it still names the frame that ended
                    static_cast<PickerSession*>(self->UserData)->ReleaseUndrawn(ended->FrameCount);
                };
                _newFrameHook = ImGui::AddContextHook(&_context, &hook);
                hook.Type = ImGuiContextHookType_Shutdown;
                hook.Callback = [](ImGuiContext*, ImGuiContextHook*) { Slot().reset(); };
                _shutdownHook = ImGui::AddContextHook(&_context, &hook);
            }

            ~PickerSession() {
                CloseList();
                ClosePreview();
                ImGui::RemoveContextHook(&_context, _newFrameHook);
                ImGui::RemoveContextHook(&_context, _shutdownHook);
            }

            PickerSession(const PickerSession&) = delete;
            PickerSession& operator=(const PickerSession&) = delete;

            void SetFileSystem(const FileSystem* fileSystem) {
                _fileSystem = fileSystem;
            }

            /// Lets the list go, so that the next draw of one makes it anew
            void CloseList() {
                _popup = 0;
                _thumbnails.Clear();
            }

            /// Inside the popup @p popup, once per frame: the files of @p kind, listed when the popup starts to show
            Optional<PoolString> DrawFiles(ImGuiID popup, AssetKind kind, StringView current) {
                const bool opened = Show(popup);
                bool filter = DrawSearch(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x);
                ImGui::SameLine();
                const bool rescan = IconButton(ICON_LC_REFRESH_CW, "List the files again", "picker_rescan");
                if (opened || rescan) {
                    _catalog.Rebuild(_fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem());
                    _thumbnails.ForgetFailed();
                    filter = true;
                }
                if (filter) {
                    // The filter values after `All` are the asset kinds
                    _catalog.CollectShown({}, StringView(_search), static_cast<AssetTypeFilter>(kind), _shown);
                }
                const Span<const AssetFile> files = _catalog.GetFiles();
                return DrawList(current, [this, files, kind, current](size_t index) -> Optional<PoolString> {
                    const AssetFile& file = files[_shown[index]];
                    const StringView path = file.path.ToStringView();
                    char label[kRowLabelSize];
                    snprintf(label, sizeof(label), "##%.*s", static_cast<int>(path.size()), path.data());
                    const bool clicked = DrawRow(label, path == current, path, [this, &file, kind](ImVec2 min, float side) {
                        ImDrawList& drawList = *ImGui::GetWindowDrawList();
                        if (kind == AssetKind::Texture) {
                            DrawTexturePicture(drawList, _thumbnails.Get(file.path), Rect{}, min, side);
                        } else {
                            DrawIcon(drawList, IconOfAssetKind(kind), GetImGuiPalette().textDisabled, min, side);
                        }
                    });
                    return clicked ? Optional<PoolString>(file.path) : Optional<PoolString>{};
                });
            }

            /// Inside the popup @p popup, once per frame: the sprites of the library
            Optional<PoolString> DrawSprites(ImGuiID popup, StringView current) {
                const bool opened = Show(popup);
                bool filter = DrawSearch(0.0f);
                const TextureLibrary& library = CoreManager::GetTextureLibrary();
                const Vector<SpriteEntry>& sprites = library.GetAll();
                // The library changes under an open list too (the control API, an accepted picture)
                const uint64_t key = LibraryListKey(library);
                filter |= opened || key != _libraryKey;
                if (filter) {
                    _libraryKey = key;
                    _shown.clear();
                    for (size_t i = 0; i < sprites.size(); ++i) {
                        if (ContainsIgnoreAsciiCase(sprites[i].name.ToStringView(), StringView(_search))) {
                            _shown.push_back(static_cast<uint32_t>(i));
                        }
                    }
                }
                return DrawList(current, [this, &sprites, current](size_t index) -> Optional<PoolString> {
                    const SpriteEntry& entry = sprites[_shown[index]];
                    const StringView name = entry.name.ToStringView();
                    char label[kRowLabelSize];
                    snprintf(label, sizeof(label), "##%.*s", static_cast<int>(name.size()), name.data());
                    const bool clicked = DrawRow(label, name == current, name, [this, &entry](ImVec2 min, float side) {
                        DrawTexturePicture(*ImGui::GetWindowDrawList(), _thumbnails.Get(entry.texturePath), entry.srcRect, min, side);
                    });
                    return clicked ? Optional<PoolString>(entry.name) : Optional<PoolString>{};
                });
            }

            /// The picture of the texture at @p path in the tooltip that is open, loaded for as long as one is drawn
            void DrawPreview(PoolString path, const Rect& srcRect) {
                if (path != _previewPath) {
                    ClosePreview();
                    _previewPath = path;
                }
                _previewFrame = ImGui::GetFrameCount();
                const float side = ImGui::GetFontSize() * kPreviewEm;
                const ImVec2 min = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(side, side));
                DrawTexturePicture(*ImGui::GetWindowDrawList(), _preview.Get(path), srcRect, min, side);
            }

        private:
            static UniquePtr<PickerSession>& Slot() {
                static UniquePtr<PickerSession> slot;
                return slot;
            }

            void ClosePreview() {
                _previewPath = PoolString{};
                _preview.Clear();
            }

            void ReleaseUndrawn(int endedFrame) {
                if (_popup != 0 && _popupFrame != endedFrame) {
                    CloseList();
                }
                if (!_previewPath.Empty() && _previewFrame != endedFrame) {
                    ClosePreview();
                }
            }

            /// @return Whether the popup @p popup starts to show: the session held no list or another one's
            bool Show(ImGuiID popup) {
                const bool opened = popup != _popup;
                if (opened) {
                    CloseList();
                    _popup = popup;
                    _search[0] = '\0';
                }
                _popupFrame = ImGui::GetFrameCount();
                return opened;
            }

            /// The search box, @p reserved pixels short of the list's width; @return whether the text changed
            bool DrawSearch(float reserved) {
                if (ImGui::IsWindowAppearing()) {
                    ImGui::SetKeyboardFocusHere();
                }
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * kListWidthEm - reserved);
                return ImGui::InputTextWithHint("##picker_search", "Search", _search, sizeof(_search));
            }

            /// "(none)" and the rows of `_shown`, only those in view; @p drawShown answers the value of a clicked row
            Optional<PoolString> DrawList(StringView current, FunctionRef<Optional<PoolString>(size_t)> drawShown) {
                Optional<PoolString> chosen;
                const float em = ImGui::GetFontSize();
                if (ImGui::BeginChild("##picker_list", ImVec2(em * kListWidthEm, em * kListHeightEm), ImGuiChildFlags_Borders)) {
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(_shown.size() + 1), em * kRowPictureEm + ImGui::GetStyle().ItemSpacing.y);
                    while (clipper.Step()) {
                        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                            if (row > 0) {
                                if (Optional<PoolString> clicked = drawShown(static_cast<size_t>(row - 1))) {
                                    chosen = clicked;
                                }
                            } else if (DrawRow(kNoneLabel, current.empty(), kNoneText, [](ImVec2, float) {})) {
                                chosen = PoolString{};
                            }
                        }
                    }
                }
                ImGui::EndChild();
                return chosen;
            }

            ImGuiContext& _context;
            ImGuiID _newFrameHook = 0;
            ImGuiID _shutdownHook = 0;
            const FileSystem* _fileSystem = nullptr;

            ImGuiID _popup = 0;  ///< the popup whose list is held; 0: none
            int _popupFrame = 0;
            char _search[kSearchSize] = {};
            AssetCatalog _catalog;
            Vector<uint32_t> _shown;  ///< indices into the catalog's files or the library's sprites
            uint64_t _libraryKey = 0;
            SpriteTextureCache _thumbnails;

            PoolString _previewPath;
            int _previewFrame = 0;
            SpriteTextureCache _preview;
        };

        /// The button, its tooltip and its popup; @p drawList draws the popup's content and answers the clicked value
        Optional<PoolString> DrawPicker(const char* id, const char* icon, StringView current, FunctionRef<void()> drawTooltip, FunctionRef<Optional<PoolString>(ImGuiID)> drawList) {
            ImGui::PushID(id);
            const ImGuiID popup = ImGui::GetID(kPopupId);
            ImGui::PopID();
            const bool clicked = IconButton(icon, nullptr, id);
            const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
            // Appended to, not set: whoever draws the field may add a text of its own to the same tooltip
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
                drawTooltip();
                ImGui::EndTooltip();
            }

            Optional<PoolString> picked;
            ImGui::PushID(id);
            if (clicked) {
                // Lists the files again even when the list of this popup is still held from the frame before
                PickerSession::Get().CloseList();
                ImGui::OpenPopup(kPopupId);
            }
            if (ImGui::BeginPopup(kPopupId)) {
                if (disabled) {
                    ImGui::CloseCurrentPopup();
                } else if (const Optional<PoolString> chosen = drawList(popup)) {
                    if (chosen->ToStringView() != current) {
                        picked = chosen;
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
            return picked;
        }

    }  // namespace

    Optional<PoolString> DrawAssetPicker(const char* id, AssetKind kind, StringView current) {
        ASSERT(kind != AssetKind::None, "a picker needs the kind of file it lists");
        return DrawPicker(
            id, ICON_LC_FOLDER_SEARCH, current,
            [kind, current] {
                if (current.empty()) {
                    ImGui::TextUnformatted("Pick a file");
                    return;
                }
                if (kind == AssetKind::Texture) {
                    PickerSession::Get().DrawPreview(PoolString::Intern(current), Rect{});
                }
                ImGui::Text("%s %.*s", IconOfAssetKind(kind), static_cast<int>(current.size()), current.data());
            },
            [kind, current](ImGuiID popup) { return PickerSession::Get().DrawFiles(popup, kind, current); });
    }

    Optional<PoolString> DrawSpritePicker(const char* id, StringView current) {
        return DrawPicker(
            id, ICON_LC_IMAGES, current,
            [current] {
                if (current.empty()) {
                    ImGui::TextUnformatted("Pick a sprite");
                    return;
                }
                const SpriteEntry* entry = CoreManager::GetTextureLibrary().GetSprite(PoolString::Intern(current));
                if (entry != nullptr) {
                    PickerSession::Get().DrawPreview(entry->texturePath, entry->srcRect);
                }
                ImGui::Text("%.*s", static_cast<int>(current.size()), current.data());
                if (entry != nullptr) {
                    ImGui::TextDisabled("%s", entry->texturePath.CStr());
                } else {
                    ImGui::TextColored(GetImGuiPalette().warning, "Not in the sprite library");
                }
            },
            [current](ImGuiID popup) { return PickerSession::Get().DrawSprites(popup, current); });
    }

    void ContinueFieldAfterPicker(float fieldWidth) {
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        const float taken = ImGui::GetItemRectSize().x + spacing;
        ImGui::SameLine(0.0f, spacing);
        ImGui::SetNextItemWidth(eastl::max(1.0f, fieldWidth - taken));
    }

    void DrawPickedValue(const char* label, StringView value) {
        const StringView shown = value.empty() ? kNoneText : value;
        char text[kShownValueSize];
        snprintf(text, sizeof(text), "%.*s", static_cast<int>(shown.size()), shown.data());
        ImGui::InputText(label, text, sizeof(text), ImGuiInputTextFlags_ReadOnly);
    }

    void SetAssetPickerFileSystem(const FileSystem* fileSystem) {
        PickerSession::Get().SetFileSystem(fileSystem);
    }

}  // namespace BECore
