#pragma once

#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <cstdint>

namespace BECore {

    class ThemeEditorPanelModel;

    /**
     * @brief The drawer of the slot `themeTokens`: the colour tokens of the shown theme, a picker each
     *
     * The picker is the editor's own `Color` field drawer, so the swatch, the channels and the picker window are those of the inspector. A change
     * reaches the model once per changed colour. A token the theme does not define itself shows the default theme's colour, and editing it
     * defines it in this theme. The rows are made again only when the model's revision or the shown theme moved.
     */
    class ThemeEditorSlot {
    public:
        explicit ThemeEditorSlot(ThemeEditorPanelModel& model) : _model(model) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

    private:
        struct Row {
            PoolString token;
            Color color;
            /// The theme defines the token itself; otherwise `color` is the default theme's, or none when no theme has it
            bool own = false;
            bool defined = false;
        };

        void Draw();
        void RebuildRowsIfStale();
        void DrawRow(const Row& row, int id);
        /// The room the asset's elements below the slot take
        [[nodiscard]] float GetFooterHeight() const;

        ThemeEditorPanelModel& _model;
        PanelSlotHandle _slot;
        Vector<Row> _rows;
        uint64_t _rowsRevision = 0;
        PoolString _rowsTheme;
    };

}  // namespace BECore
