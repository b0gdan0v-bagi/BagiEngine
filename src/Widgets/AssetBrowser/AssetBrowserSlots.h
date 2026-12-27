#pragma once

#include <BECore/PoolString/PoolString.h>
#include <Widgets/AssetBrowser/Tree/AssetTree.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/TextureEditor/SpriteTextureCache.h>
#include <cstdint>

struct ImVec2;

namespace BECore {

    class AssetBrowserPanelModel;
    struct AssetFile;
    struct AssetFolder;

    /**
     * @brief The drawers of `AssetBrowserPanel.xml` that the format cannot say: the chips of the kinds, the path line over the tree of files or the
     * grid of the pictures, and under the list the chosen file
     *
     * Owned by `AssetBrowserPanelModel`, which registers them as the slots `assetKinds` and `assetTree` in its `Initialize` and takes them back when
     * it dies. **A slot notes, the model applies**: a click is handed to the model (`Note...`) and applied in its `EndUpdate`, because applying it
     * inside the walk would change the rows that are being drawn. The thumbnails live here: only a row or a tile in view loads its texture, and of
     * those gone from view
     * a bounded amount stays held (`SpriteTextureCache::Trim`).
     */
    class AssetBrowserSlots {
    public:
        explicit AssetBrowserSlots(AssetBrowserPanelModel& model) : _model(model) {}

        /// Registers the slots in the global `PanelSlots`; the handles end with this object
        void Register();

        /// Lets go of every thumbnail (the panel closed); a later draw loads what it shows again
        void ReleaseThumbnails() {
            _thumbnails.Clear();
        }

    private:
        /// The row that stays at its place on screen when the rows are made again
        struct Anchor {
            AssetTreeSection section = AssetTreeSection::All;
            PoolString path;
            float offset = 0.0f;  ///< of its top below the top of the view
        };

        static constexpr size_t kChipLabelSize = 48;

        void DrawKinds();
        /// The labels of the chips, with the counts of the catalog
        void MakeChipLabels();
        void Draw();
        /// Tells the model when an edit may just have been made or saved: a button released, Enter, or the panel drawn again after frames without it
        void NoteEdits();
        /// The window of the list above the chosen file, its lower border dragged; ended with `ImGui::EndChild()`
        static void BeginListAboveDetail();
        /// The tree or the grid in a window of its own; @p moved: the list is another window than in the frame before
        void DrawList(float rowHeight, bool grid, bool moved);
        /// The chosen file: its name, its folder, the button that opens its window and what the editor's detail view draws of it
        void DrawDetail();
        void DrawDetailHeader(PoolString path, bool canOpen);
        /// The line over the list: where the topmost row is, or how much a search found, and the buttons of the list
        void DrawPathLine(float rowHeight, bool grid);
        /// The folders of the topmost row, the deepest ones that fit @p width
        void DrawPath(float rowHeight, float width);
        void DrawPathPart(const AssetFolder& folder, const char* label, float width);
        /// Sets the scroll of the list begun next: to what the model asked to reveal, else to what keeps the anchor where it was
        void PlaceTree(float rowHeight, bool moved);
        /// In the grid's window, after it moved: its scroll as it was, lower when that keeps the selected tile in view
        void PlaceGrid(float rowHeight, size_t columns);
        /// A file was clicked: the second press of a double click opens it
        void NoteChosen(PoolString path, bool onRecentRow);
        /// A second press of a double click opens the file the first one chose: the rows may have moved under the pointer in between
        void NotePress();
        /// The mark of a file with unsaved edits, centred at @p center
        static void DrawUnsavedMark(const ImVec2& center);
        void DrawRows(float rowHeight);
        /// Returns true on the frame the row is chosen
        bool DrawRow(const AssetTreeRow& row, float height);
        void DrawRowContent(const AssetTreeRow& row, PoolString path, const ImVec2& min, const ImVec2& max);
        void DrawGrid(bool moved);
        void DrawTile(const AssetFile& file, const ImVec2& size);
        void DrawDragPreview(const AssetFile& file);
        void DrawPicture(const AssetFile& file, const ImVec2& min, float side, float iconSize);

        AssetBrowserPanelModel& _model;
        SpriteTextureCache _thumbnails;
        uint32_t _catalogRevision = 0;  ///< the catalog the failed thumbnails were forgotten for
        uint32_t _rowsRevision = 0;     ///< the rows the anchor is of
        Optional<Anchor> _anchor;
        float _scroll = 0.0f;  ///< of the tree, as last drawn
        PoolString _pressedFile;
        bool _pressedRecentRow = false;
        double _chosenTime = 0.0;     ///< when `_pressedFile` was chosen, in ImGui's time
        int _drawnFrame = 0;          ///< the ImGui frame the slot was last drawn in
        bool _openedByPress = false;  ///< the press in progress has opened a file, so it chooses no row
        bool _split = false;          ///< the list of the frame before stood above the chosen file
        float _gridScroll = 0.0f;     ///< of the grid, as last drawn

        Array<Array<char, kChipLabelSize>, EnumUtils<AssetTypeFilter>::Count()> _chipLabels{};
        uint32_t _chipRevision = 0;  ///< the catalog the labels of the chips count
        Vector<uint32_t> _pathFolders;

        PanelSlotHandle _kindsSlot;
        PanelSlotHandle _slot;
    };

}  // namespace BECore
