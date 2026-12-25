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

    /**
     * @brief The drawer of `AssetBrowserPanel.xml` that the format cannot say: the tree of files, or the grid of the pictures
     *
     * Owned by `AssetBrowserPanelModel`, which registers it as the slot `assetTree` in its `Initialize` and takes it back when it dies. **A slot notes,
     * the model applies**: a clicked folder or file is handed to the model (`Note...`) and applied in its `EndUpdate`, because applying it inside the
     * walk would change the rows that are being drawn. The thumbnails live here: only a row or a tile in view loads its texture.
     */
    class AssetBrowserSlots {
    public:
        explicit AssetBrowserSlots(AssetBrowserPanelModel& model) : _model(model) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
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

        void Draw();
        /// Sets the scroll of the list begun next: to what the model asked to reveal, else to what keeps the anchor where it was
        void PlaceTree(float rowHeight);
        /// A second press of a double click opens the file the first one chose: the rows may have moved under the pointer in between
        void NotePress();
        void DrawRows(float rowHeight);
        /// Returns true on the frame the row is chosen
        bool DrawRow(const AssetTreeRow& row, float height);
        void DrawRowContent(const AssetTreeRow& row, PoolString path, const ImVec2& min, const ImVec2& max);
        void DrawGrid();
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
        bool _openedByPress = false;  ///< the press in progress has opened a file, so it chooses no row

        PanelSlotHandle _slot;
    };

}  // namespace BECore
