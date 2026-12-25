#include "AssetBrowserSlots.h"

#include <BECore/File/Path.h>
#include <Widgets/AssetBrowser/AssetBrowserPanelModel.h>
#include <Widgets/AssetBrowser/AssetDrag.h>
#include <Widgets/AssetBrowser/AssetKindIcon.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteLibraryPanel.h>
#include <cfloat>
#include <cstdio>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "assetTree";

        constexpr const char* kTreeId = "##tree";
        constexpr const char* kGridId = "##grid";

        // Sizes in em, so a row and a tile follow the font scale
        constexpr float kIndentEm = 1.0f;
        constexpr float kRowIconEm = 1.4f;
        constexpr float kTileWidthEm = 7.0f;
        constexpr float kPictureEm = 5.0f;
        constexpr float kTilePaddingEm = 0.25f;
        constexpr float kIconEm = 2.5f;
        constexpr float kCheckerCellEm = 0.6f;
        constexpr float kHalf = 0.5f;
        /// A longer name is cut in the ImGui label only; a row and a tile are told apart by their paths
        constexpr size_t kLabelSize = 256;
        constexpr size_t kCountSize = 16;

        const char* TitleOfSection(AssetTreeSection section) {
            switch (section) {
                case AssetTreeSection::Changed:
                    return "Changed by agent";
                case AssetTreeSection::Recent:
                    return "Recent";
                case AssetTreeSection::All:
                    break;
            }
            return "All files";
        }

        void WriteLabel(char (&label)[kLabelSize], StringView name) {
            snprintf(label, sizeof(label), "##%.*s", static_cast<int>(name.size()), name.data());
        }

    }  // namespace

    void AssetBrowserSlots::Register() {
        // The closure keeps `this` only: it is called inside the frame and the handle ends with this object
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] { Draw(); });
    }

    void AssetBrowserSlots::Draw() {
        // The slot is drawn whenever the panel is, so it is the one to say where the pointer is
        _model.NotePointerOver(ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows));
        if (_catalogRevision != _model.GetCatalogRevision()) {
            _catalogRevision = _model.GetCatalogRevision();
            _thumbnails.ForgetFailed();
        }

        const AssetBrowserView& view = _model.GetView();
        const bool grid = view.grid && view.typeFilter == AssetTypeFilter::Texture;
        const float rowHeight = ImGui::GetFrameHeight();
        if (!grid) {
            PlaceTree(rowHeight);
        }
        // The two views are two windows, so each keeps its own scroll
        if (ImGui::BeginChild(grid ? kGridId : kTreeId, ImVec2(0.0f, 0.0f), ImGuiChildFlags_NavFlattened)) {
            if (grid) {
                DrawGrid();
            } else {
                NotePress();
                DrawRows(rowHeight);
            }
        }
        ImGui::EndChild();
    }

    void AssetBrowserSlots::PlaceTree(float rowHeight) {
        const AssetTree& tree = _model.GetTree();
        const AssetCatalog& catalog = _model.GetCatalog();
        const Span<const AssetTreeRow> rows = tree.GetRows();
        float scroll = -1.0f;  // ImGui's "leave it"

        if (const Optional<PoolString> reveal = _model.TakeRevealRequest()) {
            if (const Optional<uint32_t> row = tree.FindRow(catalog, *reveal)) {
                const float top = static_cast<float>(*row) * rowHeight;
                const float height = ImGui::GetContentRegionAvail().y;
                if (top < _scroll || top + rowHeight > _scroll + height) {
                    scroll = eastl::max(0.0f, top - (height - rowHeight) * kHalf);
                }
            }
        } else if (_anchor && _rowsRevision != _model.GetRowsRevision()) {
            // A file clicked in a section may have left it, so its row in the tree stands for it then
            Optional<uint32_t> found = tree.FindRow(catalog, _anchor->path);
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].section == _anchor->section && rows[i].kind != AssetTreeRowKind::Header && AssetTree::GetPath(catalog, rows[i]) == _anchor->path) {
                    found = static_cast<uint32_t>(i);
                    break;
                }
            }
            if (found) {
                scroll = eastl::max(0.0f, static_cast<float>(*found) * rowHeight - _anchor->offset);
            }
        }
        _rowsRevision = _model.GetRowsRevision();

        if (scroll >= 0.0f) {
            ImGui::SetNextWindowScroll(ImVec2(-1.0f, scroll));
        }
        // Said before the rows are drawn, so the scroll is not clamped to the length of the rows of the frame before
        ImGui::SetNextWindowContentSize(ImVec2(0.0f, static_cast<float>(rows.size()) * rowHeight));
    }

    void AssetBrowserSlots::NotePress() {
        if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !ImGui::IsWindowHovered()) {
            return;
        }
        if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            _pressedFile = PoolString{};
            _openedByPress = false;
        } else if (!_pressedFile.Empty()) {
            _model.NoteAssetClick(_pressedFile);
            _model.NoteAssetOpen(_pressedFile);
            _openedByPress = true;
        }
    }

    void AssetBrowserSlots::DrawRows(float rowHeight) {
        const Span<const AssetTreeRow> rows = _model.GetTree().GetRows();
        const AssetCatalog& catalog = _model.GetCatalog();
        const float scroll = ImGui::GetScrollY();
        const auto anchorAt = [&](size_t i) { return Anchor{rows[i].section, AssetTree::GetPath(catalog, rows[i]), static_cast<float>(i) * rowHeight - scroll}; };
        Optional<Anchor> chosen;

        ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()), rowHeight);
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                if (DrawRow(rows[static_cast<size_t>(i)], rowHeight)) {
                    chosen = anchorAt(static_cast<size_t>(i));
                }
            }
        }
        ImGui::PopStyleVar();

        _scroll = scroll;
        _anchor = chosen;
        // Without a click the topmost file or folder holds; at the very top the list stays there, so a section that appears is seen
        if (!_anchor && scroll > 0.0f) {
            size_t first = static_cast<size_t>(scroll / rowHeight);
            while (first < rows.size() && rows[first].kind == AssetTreeRowKind::Header) {
                ++first;
            }
            if (first < rows.size()) {
                _anchor = anchorAt(first);
            }
        }
    }

    bool AssetBrowserSlots::DrawRow(const AssetTreeRow& row, float height) {
        if (row.kind == AssetTreeRowKind::Header) {
            const ImVec2 min = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
            const float padding = ImGui::GetStyle().FramePadding.x * kHalf;
            const ImVec2 at(min.x + padding, min.y + (height - ImGui::GetTextLineHeight()) * kHalf);
            ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_TextDisabled), TitleOfSection(row.section));
            return false;
        }

        const AssetCatalog& catalog = _model.GetCatalog();
        const PoolString path = AssetTree::GetPath(catalog, row);
        const bool folder = row.kind == AssetTreeRowKind::Folder;
        char label[kLabelSize];
        WriteLabel(label, PathFilename(path.ToStringView()));

        // A file of a section is a row of the tree too
        ImGui::PushID(static_cast<int>(row.section));
        ImGui::PushID(path.CStr());
        const bool selected = !folder && path.ToStringView() == _model.GetView().selectedPath;
        const bool pressed = ImGui::Selectable(label, selected, ImGuiSelectableFlags_None, ImVec2(0.0f, height));
        // Without a released button the press was the keyboard's
        const bool chosen = IsTreeRowChosen() || (pressed && !ImGui::IsMouseReleased(ImGuiMouseButton_Left));
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const bool visible = ImGui::IsItemVisible();
        bool dragged = false;
        if (!folder) {
            const AssetFile& file = catalog.GetFiles()[row.index];
            dragged = DrawAssetDragSource(file.kind, path.ToStringView(), [this, &file] { DrawDragPreview(file); });
        }
        if (!dragged) {
            ItemTooltip(path.CStr());
        }
        ImGui::PopID();
        ImGui::PopID();

        if (visible) {
            DrawRowContent(row, path, min, max);
        }
        if (!chosen || _openedByPress) {
            return false;
        }
        if (folder) {
            _model.NoteFolderClick(path);
        } else {
            _pressedFile = path;
            _model.NoteAssetClick(path);
        }
        return true;
    }

    void AssetBrowserSlots::DrawRowContent(const AssetTreeRow& row, PoolString path, const ImVec2& min, const ImVec2& max) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImGuiStyle& style = ImGui::GetStyle();
        const float em = ImGui::GetFontSize();
        const float padding = style.FramePadding.x * kHalf;
        const float textTop = min.y + (max.y - min.y - ImGui::GetTextLineHeight()) * kHalf;
        const float iconBox = em * kRowIconEm;
        float x = min.x + padding + static_cast<float>(row.depth) * em * kIndentEm;
        float right = max.x - padding;

        if (row.kind == AssetTreeRowKind::Folder) {
            drawList->AddText(ImVec2(x, textTop), ImGui::GetColorU32(ImGuiCol_TextDisabled), row.open ? ICON_LC_CHEVRON_DOWN : ICON_LC_CHEVRON_RIGHT);
            char count[kCountSize];
            snprintf(count, sizeof(count), "%u", row.count);
            right -= ImGui::CalcTextSize(count).x;
            drawList->AddText(ImVec2(right, textTop), ImGui::GetColorU32(ImGuiCol_TextDisabled), count);
            right -= padding;
        } else {
            const float side = eastl::min(iconBox, max.y - min.y);
            DrawPicture(_model.GetCatalog().GetFiles()[row.index], ImVec2(x, min.y + (max.y - min.y - side) * kHalf), side, em);
        }
        x += iconBox + style.ItemInnerSpacing.x;

        const StringView name = PathFilename(path.ToStringView());
        const ImVec2 nameMax(right, textTop + ImGui::GetTextLineHeight());
        ImGui::RenderTextEllipsis(drawList, ImVec2(x, textTop), nameMax, nameMax.x, name.data(), name.data() + name.size(), nullptr);
    }

    void AssetBrowserSlots::DrawGrid() {
        const Span<const AssetFile> files = _model.GetCatalog().GetFiles();
        const Span<const uint32_t> shown = _model.GetTree().GetMatches();
        const ImGuiStyle& style = ImGui::GetStyle();
        const float em = ImGui::GetFontSize();
        // Padding above the picture, under it and under the name
        const ImVec2 tile(em * kTileWidthEm, em * (kPictureEm + kTilePaddingEm * 3.0f) + ImGui::GetTextLineHeight());
        const float fitting = (ImGui::GetContentRegionAvail().x + style.ItemSpacing.x) / (tile.x + style.ItemSpacing.x);
        const size_t columns = static_cast<size_t>(eastl::max(1.0f, fitting));
        const size_t rows = (shown.size() + columns - 1) / columns;

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows), tile.y + style.ItemSpacing.y);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const size_t first = static_cast<size_t>(row) * columns;
                const size_t end = eastl::min(first + columns, static_cast<size_t>(shown.size()));
                for (size_t i = first; i < end; ++i) {
                    if (i != first) {
                        ImGui::SameLine();
                    }
                    DrawTile(files[shown[i]], tile);
                }
            }
        }
    }

    void AssetBrowserSlots::DrawTile(const AssetFile& file, const ImVec2& size) {
        const StringView name = PathFilename(file.path.ToStringView());
        const bool selected = file.path.ToStringView() == _model.GetView().selectedPath;
        char label[kLabelSize];
        WriteLabel(label, name);

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::PushID(file.path.CStr());
        // The first click of a double click selects, the second opens
        if (ImGui::Selectable(label, selected, ImGuiSelectableFlags_AllowDoubleClick, size)) {
            _model.NoteAssetClick(file.path);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                _model.NoteAssetOpen(file.path);
            }
        }
        ImGui::PopID();
        // The clipper submits whole rows: a tile that does not show draws and loads nothing
        const bool visible = ImGui::IsItemVisible();
        const float em = ImGui::GetFontSize();
        const bool dragged = DrawAssetDragSource(file.kind, file.path.ToStringView(), [this, &file] { DrawDragPreview(file); });
        if (!dragged) {
            ItemTooltip(file.path.CStr());
        }
        if (!visible) {
            return;
        }

        const float padding = em * kTilePaddingEm;
        const float side = em * kPictureEm;
        const ImVec2 pictureMin(origin.x + (size.x - side) * kHalf, origin.y + padding);
        DrawPicture(file, pictureMin, side, em * kIconEm);

        const char* nameEnd = name.data() + name.size();
        const ImVec2 nameSize = ImGui::CalcTextSize(name.data(), nameEnd);
        const ImVec2 nameMin(origin.x + eastl::max(0.0f, (size.x - nameSize.x) * kHalf), pictureMin.y + side + padding);
        const ImVec2 nameMax(origin.x + size.x, nameMin.y + ImGui::GetTextLineHeight());
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), nameMin, nameMax, nameMax.x, name.data(), nameEnd, &nameSize);
    }

    void AssetBrowserSlots::DrawDragPreview(const AssetFile& file) {
        const float em = ImGui::GetFontSize();
        const float side = em * kPictureEm;
        const ImVec2 min = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(side, side));
        DrawPicture(file, min, side, em * kIconEm);
        const StringView name = PathFilename(file.path.ToStringView());
        ImGui::TextUnformatted(name.data(), name.data() + name.size());
    }

    void AssetBrowserSlots::DrawPicture(const AssetFile& file, const ImVec2& min, float side, float iconSize) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImGuiPalette& palette = GetImGuiPalette();
        const ImVec2 max(min.x + side, min.y + side);
        const ITexture* texture = file.kind == AssetKind::Texture ? _thumbnails.Get(file.path) : nullptr;
        if (texture != nullptr) {
            DrawCheckerRect(drawList, min, max, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg), ImGui::GetFontSize() * kCheckerCellEm);
            const FitSize fit = FitInside(texture->GetWidth(), texture->GetHeight(), side, side, true);
            if (fit.w <= 0.0f || fit.h <= 0.0f) {
                return;
            }
            const ImVec2 imageMin(min.x + (side - fit.w) * kHalf, min.y + (side - fit.h) * kHalf);
            const ImVec2 imageMax(imageMin.x + fit.w, imageMin.y + fit.h);
            const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture->GetNativeHandle()));
            drawList->AddImage(id, imageMin, imageMax);
            return;
        }

        // A texture with no picture is one that did not load
        const bool failed = file.kind == AssetKind::Texture;
        const char* icon = failed ? ICON_LC_IMAGE_OFF : IconOfAssetKind(file.kind);
        ImFont* font = ImGui::GetFont();
        const ImVec2 extent = font->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, icon);
        const ImVec2 at(min.x + (side - extent.x) * kHalf, min.y + (side - extent.y) * kHalf);
        drawList->AddText(font, iconSize, at, ImGui::GetColorU32(failed ? palette.warning : palette.textDisabled), icon);
    }

}  // namespace BECore
