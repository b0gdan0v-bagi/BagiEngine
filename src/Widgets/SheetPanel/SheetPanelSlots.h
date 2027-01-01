#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Values/Notation/NotationLayout.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class SheetPanelModel;

    CORE_ENUM(SheetPanelLineColour, uint8_t, Text, Title, Broken, Error)

    /**
     * @brief The drawer of the slot `sheetEquations` of `SheetPanel.xml`: every row of the chosen sheet typeset, with numbers put in, its value, limits and errors
     *
     * The layouts are made again only when `SheetPanelModel::GetRevision()` or the font size moved, and only the rows in view are submitted to ImGui, so a
     * steady frame allocates nothing.
     */
    class SheetPanelSlots {
    public:
        explicit SheetPanelSlots(const SheetPanelModel& model) : _model(model) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

        /// Draws the slot into the current window
        void Draw();

        /// What the last `Draw` submitted: the rows in view, the text pieces of their formulas and their error lines
        [[nodiscard]] size_t GetDrawnRows() const {
            return _drawnRows;
        }

        [[nodiscard]] size_t GetDrawnTexts() const {
            return _drawnTexts;
        }

        [[nodiscard]] size_t GetDrawnErrors() const {
            return _drawnErrors;
        }

    private:
        /// A piece of a line: a typeset formula, or else a plain text
        struct Segment {
            Optional<NotationLayout> formula;
            String text;
            float width = 0.0f;
        };

        struct Line {
            Vector<Segment> segments;
            SheetPanelLineColour colour = SheetPanelLineColour::Text;
            /// From the top of the line to its baseline
            float ascent = 0.0f;
            float height = 0.0f;
        };

        struct Block {
            Vector<Line> lines;
            float top = 0.0f;
            float height = 0.0f;
        };

        void Build(float fontSize);
        void AddFormula(Line& line, const NotationNode& node) const;
        void AddText(Line& line, String text) const;
        void Finish(Block& block, Line line);
        void DrawLine(const Line& line, float x, float y);

        const SheetPanelModel& _model;
        Vector<Block> _blocks;
        /// Of the whole content
        float _width = 0.0f;
        float _height = 0.0f;
        float _fontSize = 0.0f;
        Optional<uint64_t> _builtRevision;
        size_t _drawnRows = 0;
        size_t _drawnTexts = 0;
        size_t _drawnErrors = 0;
        PanelSlotHandle _equationsSlot;
    };

}  // namespace BECore
