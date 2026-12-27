#include "AssetBrowserSlots.h"

#include <BECore/File/Path.h>
#include <Widgets/AssetBrowser/AssetBrowserPanelModel.h>
#include <Widgets/AssetBrowser/AssetDetail.h>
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
        constexpr StringView kKindsSlotName = "assetKinds";

        /// The chips in their order; the first `kKeptChips` stand even with no file
        constexpr AssetTypeFilter kChipOrder[] = {AssetTypeFilter::All,        AssetTypeFilter::Config,   AssetTypeFilter::Texture,   AssetTypeFilter::Sound,
                                                  AssetTypeFilter::Model,      AssetTypeFilter::Font,     AssetTypeFilter::Scene,     AssetTypeFilter::Node,
                                                  AssetTypeFilter::UiDocument, AssetTypeFilter::Material, AssetTypeFilter::HeightMap, AssetTypeFilter::Other};
        static_assert(eastl::size(kChipOrder) == EnumUtils<AssetTypeFilter>::Count());
        constexpr size_t kKeptChips = 5;

        constexpr const char* kTreeId = "##tree";
        constexpr const char* kGridId = "##grid";

        /// Of the height under the path line, what the list takes until its border is dragged
        constexpr float kListShare = 0.55f;
        // Neither the list nor the chosen file is dragged or squeezed below these many widget rows; a panel too low for both scrolls
        constexpr float kMinListRows = 4.0f;
        constexpr float kMinDetailRows = 6.0f;
        /// Of what the detail view draws, under the header of the file
        constexpr float kMinDetailBodyRows = 3.0f;

        // Sizes in em, so a row and a tile follow the font scale
        constexpr float kIndentEm = 1.0f;
        constexpr float kRowIconEm = 1.4f;
        constexpr float kTileWidthEm = 7.0f;
        constexpr float kPictureEm = 5.0f;
        constexpr float kTilePaddingEm = 0.25f;
        constexpr float kIconEm = 2.5f;
        constexpr float kCheckerCellEm = 0.6f;
        /// Of the mark on a file a client changed
        constexpr float kMarkRadiusEm = 0.25f;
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

        const char* TitleOfChip(AssetTypeFilter filter) {
            switch (filter) {
                case AssetTypeFilter::All:
                    break;
                case AssetTypeFilter::Texture:
                    return "Sprites";
                case AssetTypeFilter::Font:
                    return "Fonts";
                case AssetTypeFilter::Sound:
                    return "Sounds";
                case AssetTypeFilter::Scene:
                    return "Scenes";
                case AssetTypeFilter::Node:
                    return "Nodes";
                case AssetTypeFilter::UiDocument:
                    return "Screens";
                case AssetTypeFilter::Config:
                    return "Configs";
                case AssetTypeFilter::Model:
                    return "Models";
                case AssetTypeFilter::Material:
                    return "Materials";
                case AssetTypeFilter::HeightMap:
                    return "Height maps";
                case AssetTypeFilter::Other:
                    return "Other";
            }
            return "All";
        }

        /// A button that is bare text until it is pointed at
        bool TextButton(const char* label, float width, float height) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{});
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().textDisabled);
            const bool clicked = BlendedButton(label, width, height);
            ImGui::PopStyleColor(2);
            return clicked;
        }

        void WriteLabel(char (&label)[kLabelSize], StringView name) {
            snprintf(label, sizeof(label), "##%.*s", static_cast<int>(name.size()), name.data());
        }

    }  // namespace

    void AssetBrowserSlots::Register() {
        // The closures keep `this` only: they are called inside the frame and the handles end with this object
        _kindsSlot = PanelSlots::GetInstance().Register(kKindsSlotName, [this] { DrawKinds(); });
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] { Draw(); });
    }

    void AssetBrowserSlots::DrawKinds() {
        if (_chipRevision != _model.GetCatalogRevision()) {
            _chipRevision = _model.GetCatalogRevision();
            MakeChipLabels();
        }

        const AssetTypeFilter chosen = _model.GetView().typeFilter;
        const ImGuiStyle& style = ImGui::GetStyle();
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        bool first = true;
        for (size_t i = 0; i < eastl::size(kChipOrder); ++i) {
            const AssetTypeFilter filter = kChipOrder[i];
            const bool current = filter == chosen;
            if (i >= kKeptChips && !current && _model.GetTree().GetKindCount(filter) == 0) {
                continue;
            }
            const char* label = _chipLabels[static_cast<size_t>(filter)].data();
            const float width = ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
            if (!first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) {
                ImGui::SameLine();
            }
            first = false;

            bool clicked = false;
            if (current) {
                ImGui::PushStyleColor(ImGuiCol_Button, GetImGuiPalette().accentMuted);
                const ScopedHoverSnap snap(true);
                clicked = BlendedButton(label);
                ImGui::PopStyleColor();
            } else {
                clicked = TextButton(label, 0.0f, 0.0f);
            }
            if (clicked) {
                _model.NoteFilterClick(filter);
            }
        }
    }

    void AssetBrowserSlots::MakeChipLabels() {
        for (const AssetTypeFilter filter : kChipOrder) {
            const StringView name = EnumUtils<AssetTypeFilter>::ToString(filter);
            Array<char, kChipLabelSize>& label = _chipLabels[static_cast<size_t>(filter)];
            snprintf(label.data(), label.size(), "%s %u##%.*s", TitleOfChip(filter), _model.GetTree().GetKindCount(filter), static_cast<int>(name.size()), name.data());
        }
    }

    void AssetBrowserSlots::Draw() {
        // Before the early return: with nothing to list, what was drawn is unused too
        _thumbnails.Trim();
        NoteEdits();
        // The slot is drawn whenever the panel is, so it is the one to say where the pointer is
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
        _model.NotePointerOver(hovered);
        // Over the whole panel: what appears under a double click must not take its second press from the file
        if (hovered) {
            NotePress();
        }
        if (_catalogRevision != _model.GetCatalogRevision()) {
            _catalogRevision = _model.GetCatalogRevision();
            _thumbnails.ForgetFailed();
        }

        const AssetBrowserView& view = _model.GetView();
        const bool grid = view.grid && view.typeFilter == AssetTypeFilter::Texture;
        const float rowHeight = ImGui::GetFrameHeight();
        DrawPathLine(rowHeight, grid);
        if (IAssetDetailView* const detail = AssetDetailViewRegistry::GetInstance().Get(); detail != nullptr && !view.hasSelection) {
            detail->CloseDetail();
        }
        // With nothing to list the empty state of the asset follows the line
        if (view.showEmpty) {
            return;
        }
        const bool split = view.hasSelection;
        const bool moved = split != _split;
        _split = split;
        if (split) {
            BeginListAboveDetail();
        }
        DrawList(rowHeight, grid, moved);
        if (split) {
            ImGui::EndChild();
            DrawDetail();
        }
    }

    void AssetBrowserSlots::NoteEdits() {
        const bool shownAgain = ImGui::GetFrameCount() != _drawnFrame + 1;
        _drawnFrame = ImGui::GetFrameCount();
        if (shownAgain || ImGui::IsMouseReleased(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
            _model.NoteUnsavedCause();
        }
        // The press that opened a file is over a frame after its release; a row chosen by the keyboard counts again then
        if (_openedByPress && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            _openedByPress = false;
        }
    }

    void AssetBrowserSlots::DrawUnsavedMark(const ImVec2& center) {
        ImGui::GetWindowDrawList()->AddCircleFilled(center, ImGui::GetFontSize() * kMarkRadiusEm, ImGui::GetColorU32(GetImGuiPalette().modified));
    }

    void AssetBrowserSlots::BeginListAboveDetail() {
        const float free = ImGui::GetContentRegionAvail().y - ImGui::GetStyle().ItemSpacing.y;
        const float least = ImGui::GetFrameHeightWithSpacing() * kMinListRows;
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, least), ImVec2(FLT_MAX, eastl::max(least, free - ImGui::GetFrameHeightWithSpacing() * kMinDetailRows)));
        // ImGui keeps the dragged height in its ini file
        ImGui::BeginChild("##listAboveDetail", ImVec2(0.0f, free * kListShare), ImGuiChildFlags_ResizeY | ImGuiChildFlags_NavFlattened);
    }

    void AssetBrowserSlots::DrawList(float rowHeight, bool grid, bool moved) {
        if (!grid) {
            PlaceTree(rowHeight, moved);
        }
        // The two views are two windows, so each keeps its own scroll
        if (ImGui::BeginChild(grid ? kGridId : kTreeId, ImVec2(0.0f, 0.0f), ImGuiChildFlags_NavFlattened)) {
            if (grid) {
                DrawGrid(moved);
                if (!moved) {
                    _gridScroll = ImGui::GetScrollY();
                }
            } else {
                DrawRows(rowHeight);
            }
        }
        ImGui::EndChild();
    }

    void AssetBrowserSlots::DrawDetail() {
        const AssetBrowserView& view = _model.GetView();
        const PoolString path = _model.GetSelectedFile();
        IAssetDetailView* const detail = AssetDetailViewRegistry::GetInstance().Get();
        ImGui::Separator();
        // The second press of a double click may land on what just appeared here: it opens the file and does nothing else
        const bool waiting = !_pressedFile.Empty() && ImGui::GetTime() - _chosenTime < static_cast<double>(ImGui::GetIO().MouseDoubleClickTime);
        // Disabled without the look of it, and only then: the alpha would hide what the inspector itself disables
        if (waiting) {
            ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
            ImGui::BeginDisabled();
        }
        DrawDetailHeader(path, detail != nullptr);
        if (detail != nullptr) {
            const float height = eastl::max(ImGui::GetContentRegionAvail().y, ImGui::GetFrameHeightWithSpacing() * kMinDetailBodyRows);
            // No horizontal scroll: with one, ImGui wraps text at the widest item instead of at the edge of the panel
            if (ImGui::BeginChild("##detail", ImVec2(0.0f, height), ImGuiChildFlags_NavFlattened)) {
                detail->DrawDetail(path, view.selectedKind);
            }
            ImGui::EndChild();
        }
        if (waiting) {
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
        }
    }

    void AssetBrowserSlots::DrawDetailHeader(PoolString path, bool canOpen) {
        const StringView name = PathFilename(path.ToStringView());
        const StringView folder = PathParent(path.ToStringView());
        const float side = ImGui::GetFrameHeight();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::SetCursorScreenPos(ImVec2(start.x + width - side, start.y));
        if (IconButton(ICON_LC_X, "Close: no file is chosen then", "closeFile")) {
            _model.NoteCloseFile();
        }
        ImGui::SetCursorScreenPos(start);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - side - ImGui::GetStyle().ItemSpacing.x);
        ImGui::TextUnformatted(name.data(), name.data() + name.size());
        ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().textDisabled);
        ImGui::TextUnformatted(folder.data(), folder.data() + folder.size());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();

        // Whoever draws the details opens the windows too
        if (!canOpen) {
            return;
        }
        const bool scene = _model.GetView().selectedKind == AssetKind::Scene;
        if (scene ? IconTextButton(IconOfAssetKind(AssetKind::Scene), "Show in the Scene Editor") : IconTextButton(ICON_LC_APP_WINDOW, "Open in window", "The same window a double click opens")) {
            _model.NoteAssetOpen(path);
        }
    }

    void AssetBrowserSlots::DrawPathLine(float rowHeight, bool grid) {
        const AssetBrowserView& view = _model.GetView();
        const bool pictures = view.typeFilter == AssetTypeFilter::Texture;
        const ImGuiStyle& style = ImGui::GetStyle();
        const float side = ImGui::GetFrameHeight();
        const float buttons = pictures ? side * 2.0f + style.ItemSpacing.x : side;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float right = start.x + ImGui::GetContentRegionAvail().x;

        if (AssetTree::IsSearch(view.search)) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Found: %u", static_cast<uint32_t>(_model.GetTree().GetMatches().size()));
        } else if (!grid) {
            DrawPath(rowHeight, right - start.x - buttons - style.ItemSpacing.x);
        }

        ImGui::SetCursorScreenPos(ImVec2(right - buttons, start.y));
        if (pictures) {
            if (IconButton(grid ? ICON_LC_LIST_TREE : ICON_LC_LAYOUT_GRID, grid ? "Show as a tree" : "Show as a grid", "toggleGrid")) {
                _model.NoteGridToggle();
            }
            ImGui::SameLine();
        }
        if (IconButton(ICON_LC_CHEVRONS_DOWN_UP, "Collapse all folders", "collapseAll")) {
            _model.NoteCollapseAll();
        }
    }

    void AssetBrowserSlots::DrawPath(float rowHeight, float width) {
        const Span<const AssetTreeRow> rows = _model.GetTree().GetRows();
        const AssetCatalog& catalog = _model.GetCatalog();
        // Of the frame before: the list is placed after the line is drawn
        size_t top = static_cast<size_t>(_scroll / rowHeight);
        // Under the title of a section the line is about its first file
        while (top < rows.size() && rows[top].kind == AssetTreeRowKind::Header) {
            ++top;
        }
        if (top >= rows.size() || width <= 0.0f) {
            return;
        }
        AssetTree::GetParentFolders(catalog, rows[top], _pathFolders);
        if (rows[top].kind == AssetTreeRowKind::Folder) {
            _pathFolders.push_back(rows[top].index);
        }
        if (_pathFolders.empty()) {
            return;
        }

        const Span<const AssetFolder> folders = catalog.GetFolders();
        const float padding = ImGui::GetStyle().FramePadding.x * kHalf;
        const float separator = ImGui::CalcTextSize("/").x;
        const float more = ImGui::GetFrameHeight();
        const auto widthOf = [&](size_t part) {
            const StringView name = PathFilename(folders[_pathFolders[part]].path.ToStringView());
            return ImGui::CalcTextSize(name.data(), name.data() + name.size()).x + padding * 2.0f;
        };
        size_t first = _pathFolders.size() - 1;
        float used = widthOf(first);
        while (first > 0) {
            const float next = used + separator + widthOf(first - 1);
            // What stands for the parts left out needs its room too
            if (next + (first > 1 ? more + separator : 0.0f) > width) {
                break;
            }
            used = next;
            --first;
        }

        ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, padding);
        float left = width;
        if (first > 0) {
            DrawPathPart(folders[_pathFolders[first - 1]], ICON_LC_ELLIPSIS "##pathMore", more);
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::TextDisabled("/");
            ImGui::SameLine(0.0f, 0.0f);
            left -= more + separator;
        }
        for (size_t part = first; part < _pathFolders.size(); ++part) {
            const AssetFolder& folder = folders[_pathFolders[part]];
            const StringView name = PathFilename(folder.path.ToStringView());
            char label[kLabelSize];
            snprintf(label, sizeof(label), "%.*s##path", static_cast<int>(name.size()), name.data());
            const float partWidth = eastl::max(1.0f, eastl::min(widthOf(part), left));
            DrawPathPart(folder, label, partWidth);
            left -= partWidth + separator;
            if (part + 1 < _pathFolders.size()) {
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::TextDisabled("/");
                ImGui::SameLine(0.0f, 0.0f);
            }
        }
        ImGui::PopStyleVar();
    }

    void AssetBrowserSlots::DrawPathPart(const AssetFolder& folder, const char* label, float width) {
        ImGui::PushID(folder.path.CStr());
        ImGui::AlignTextToFramePadding();
        if (TextButton(label, width, ImGui::GetFrameHeight())) {
            _model.NotePathClick(folder.path);
        }
        ItemTooltip(folder.path.CStr());
        ImGui::PopID();
    }

    void AssetBrowserSlots::PlaceTree(float rowHeight, bool moved) {
        const AssetTree& tree = _model.GetTree();
        const AssetCatalog& catalog = _model.GetCatalog();
        const Span<const AssetTreeRow> rows = tree.GetRows();
        float scroll = moved ? _scroll : -1.0f;  // -1: ImGui's "leave it"
        const float height = ImGui::GetContentRegionAvail().y;

        const bool toTop = _model.TakeScrollTopRequest();
        if (const Optional<PoolString> reveal = _model.TakeRevealRequest()) {
            if (const Optional<uint32_t> row = tree.FindRow(catalog, *reveal)) {
                const float top = static_cast<float>(*row) * rowHeight;
                if (rows[*row].kind == AssetTreeRowKind::Folder) {
                    // A folder goes to the top, so what is in it is seen
                    scroll = top;
                } else if (top < _scroll || top + rowHeight > _scroll + height) {
                    scroll = eastl::max(0.0f, top - (height - rowHeight) * kHalf);
                }
            }
        } else if (toTop) {
            scroll = 0.0f;
        } else if (_anchor && (moved || _rowsRevision != _model.GetRowsRevision())) {
            // A file clicked in a section may have left it, so its row in the tree stands for it then
            Optional<uint32_t> found = tree.FindRow(catalog, _anchor->path);
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].section == _anchor->section && rows[i].kind != AssetTreeRowKind::Header && AssetTree::GetPath(catalog, rows[i]) == _anchor->path) {
                    found = static_cast<uint32_t>(i);
                    break;
                }
            }
            if (found) {
                const float top = static_cast<float>(*found) * rowHeight;
                scroll = eastl::max(0.0f, top - _anchor->offset);
                // The clicked row stays in view of a list that got lower
                if (moved) {
                    scroll = eastl::max(scroll, top + rowHeight - height);
                }
            }
        }
        _rowsRevision = _model.GetRowsRevision();

        if (scroll >= 0.0f) {
            ImGui::SetNextWindowScroll(ImVec2(-1.0f, scroll));
        }
        // Said before the rows are drawn, so the scroll is not clamped to the length of the rows of the frame before
        ImGui::SetNextWindowContentSize(ImVec2(0.0f, static_cast<float>(rows.size()) * rowHeight));
    }

    void AssetBrowserSlots::NoteChosen(PoolString path, bool onRecentRow) {
        _pressedFile = path;
        _pressedRecentRow = onRecentRow;
        _chosenTime = ImGui::GetTime();
        _model.NoteAssetClick(path, onRecentRow);
    }

    void AssetBrowserSlots::NotePress() {
        if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            return;
        }
        if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            _pressedFile = PoolString{};
            _openedByPress = false;
        } else if (!_pressedFile.Empty()) {
            _model.NoteAssetClick(_pressedFile, _pressedRecentRow);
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
        // A mouse chooses a file when the press is let go, and not after a drag: a file dragged onto a field under the list leaves the chosen one there.
        // Without a released button the press was the keyboard's
        const bool onRelease = !folder && ImGui::GetIO().MouseSource != ImGuiMouseSource_TouchScreen;
        const bool chosen = onRelease ? pressed : IsTreeRowChosen() || (pressed && !ImGui::IsMouseReleased(ImGuiMouseButton_Left));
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
            NoteChosen(path, row.section == AssetTreeSection::Recent);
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
            if (_model.IsChanged(path)) {
                const float radius = em * kMarkRadiusEm;
                right -= radius;
                drawList->AddCircleFilled(ImVec2(right, (min.y + max.y) * kHalf), radius, ImGui::GetColorU32(GetImGuiPalette().agent));
                right -= radius + padding;
            }
            const float side = eastl::min(iconBox, max.y - min.y);
            DrawPicture(_model.GetCatalog().GetFiles()[row.index], ImVec2(x, min.y + (max.y - min.y - side) * kHalf), side, em);
        }
        x += iconBox + style.ItemInnerSpacing.x;

        const StringView name = PathFilename(path.ToStringView());
        const bool unsaved = row.kind == AssetTreeRowKind::File && _model.IsUnsaved(path);
        // The mark follows the name, so a long name is cut to leave it room
        const float markRoom = unsaved ? em * kMarkRadiusEm * 2.0f + padding : 0.0f;
        const ImVec2 nameMax(right - markRoom, textTop + ImGui::GetTextLineHeight());
        const ImVec2 nameSize = ImGui::CalcTextSize(name.data(), name.data() + name.size());
        ImGui::RenderTextEllipsis(drawList, ImVec2(x, textTop), nameMax, nameMax.x, name.data(), name.data() + name.size(), &nameSize);
        if (unsaved) {
            DrawUnsavedMark(ImVec2(eastl::min(x + nameSize.x, nameMax.x) + padding + em * kMarkRadiusEm, (min.y + max.y) * kHalf));
        }
    }

    void AssetBrowserSlots::PlaceGrid(float rowHeight, size_t columns) {
        const Span<const AssetFile> files = _model.GetCatalog().GetFiles();
        const Span<const uint32_t> shown = _model.GetTree().GetMatches();
        const StringView selected = _model.GetView().selectedPath;
        float scroll = _gridScroll;
        for (size_t i = 0; i < shown.size(); ++i) {
            if (files[shown[i]].path.ToStringView() == selected) {
                const size_t row = i / columns;
                scroll = eastl::max(scroll, static_cast<float>(row + 1) * rowHeight - ImGui::GetWindowHeight());
                break;
            }
        }
        ImGui::SetScrollY(scroll);
    }

    void AssetBrowserSlots::DrawGrid(bool moved) {
        const Span<const AssetFile> files = _model.GetCatalog().GetFiles();
        const Span<const uint32_t> shown = _model.GetTree().GetMatches();
        const ImGuiStyle& style = ImGui::GetStyle();
        const float em = ImGui::GetFontSize();
        // Padding above the picture, under it and under the name
        const ImVec2 tile(em * kTileWidthEm, em * (kPictureEm + kTilePaddingEm * 3.0f) + ImGui::GetTextLineHeight());
        const float fitting = (ImGui::GetContentRegionAvail().x + style.ItemSpacing.x) / (tile.x + style.ItemSpacing.x);
        const size_t columns = static_cast<size_t>(eastl::max(1.0f, fitting));
        const size_t rows = (shown.size() + columns - 1) / columns;

        if (moved) {
            PlaceGrid(tile.y + style.ItemSpacing.y, columns);
        }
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
        if (ImGui::Selectable(label, selected, ImGuiSelectableFlags_None, size) && !_openedByPress) {
            NoteChosen(file.path, false);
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
        const bool unsaved = _model.IsUnsaved(file.path);
        const float markRoom = unsaved ? em * kMarkRadiusEm * 2.0f + padding : 0.0f;
        const ImVec2 nameMin(origin.x + eastl::max(0.0f, (size.x - markRoom - nameSize.x) * kHalf), pictureMin.y + side + padding);
        const ImVec2 nameMax(origin.x + size.x - markRoom, nameMin.y + ImGui::GetTextLineHeight());
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), nameMin, nameMax, nameMax.x, name.data(), nameEnd, &nameSize);
        if (unsaved) {
            DrawUnsavedMark(ImVec2(eastl::min(nameMin.x + nameSize.x, nameMax.x) + padding + em * kMarkRadiusEm, nameMin.y + ImGui::GetTextLineHeight() * kHalf));
        }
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
