#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Values/Notation/Notation.h>

namespace BECore {

    /// The box of a text at a font size, as the view that draws it measures it
    struct NotationTextSize {
        float width = 0.0f;
        /// Above the baseline
        float ascent = 0.0f;
        /// Below the baseline
        float descent = 0.0f;
    };

    /// A text to draw upright
    struct NotationText {
        String text;
        /// The left end of its baseline
        Vec2 position;
        /// The font size
        float size = 0.0f;
    };

    /// A line through the points, to draw
    struct NotationStroke {
        static constexpr size_t kMaxPoints = 5;

        FixedVector<Vec2, kMaxPoints> points;
        float thickness = 0.0f;
    };

    /**
     * @brief A formula laid out: what to draw and where
     *
     * x grows right and y down, from the left end of the baseline; everything drawn is within `width`, `ascent` above the baseline and `descent` below it.
     */
    struct NotationLayout {
        float width = 0.0f;
        float ascent = 0.0f;
        float descent = 0.0f;
        Vector<NotationText> texts;
        Vector<NotationStroke> strokes;
    };

    /// Lays out a tree at the font size @p size; @p measure gives the box of a text at a size. It knows no font: what a font may lack (brackets that stretch, the signs of `&&` and `||`) is strokes
    [[nodiscard]] NotationLayout LayoutNotation(const NotationNode& node, float size, FunctionRef<NotationTextSize(StringView text, float size)> measure);

}  // namespace BECore
