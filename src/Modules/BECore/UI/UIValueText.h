#pragma once

#include <BECore/UI/UIBoxMesh.h>
#include <BECore/UI/UIRectSpec.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    /**
     * @brief The text forms of the small value types a UI file holds in one attribute: `width="90%"`, `margin="8"`, `color="0,0,0,160"`.
     *
     * Pure functions. Every Format result parses back to the same value, and a Parse of malformed text gives nullopt, so a loader can report the attribute.
     */
    namespace UIText {

        /// "220" for units, "90%" for a percent
        [[nodiscard]] String FormatLength(const UILength& length);
        /// "220", "220px" or "90%"
        [[nodiscard]] Optional<UILength> ParseLength(StringView text);

        /// "x,y": two plain fractions, the text form of an anchor or a pivot (a percent is written as the fraction, so 50% is 0.5)
        [[nodiscard]] String FormatFraction2(const Vec2& value);
        /// "x,y", each a number or `N%` (10% is 0.1); both finite
        [[nodiscard]] Optional<Vec2> ParseFraction2(StringView text);

        /// One number when the four edges are equal, otherwise "left,top,right,bottom"
        [[nodiscard]] String FormatEdges(const UIEdges& edges);
        /// One number (all edges) or "left,top,right,bottom"
        [[nodiscard]] Optional<UIEdges> ParseEdges(StringView text);

        /// "r,g,b,a"
        [[nodiscard]] String FormatColor(const Color& color);
        /// "r,g,b,a" (0 to 255 each), "#RRGGBB" or "#RRGGBBAA"
        [[nodiscard]] Optional<Color> ParseColor(StringView text);

        /// A colour as a file writes it: a literal, or a reference to a theme token (`@primary`, UIThemes)
        struct ColorRef {
            Color color;       ///< the literal; transparent for a token (its colour is the theme's)
            PoolString token;  ///< empty: a literal
        };

        /// How a parser makes the PoolString of the token name it found; nothing refuses the text. A loader passes its reader's IDeserializer::MakePoolName
        using TokenPool = FunctionRef<Optional<PoolString>(StringView)>;

        /// The TokenPool of a text no reader guards: PoolString::Intern
        [[nodiscard]] Optional<PoolString> InternTokenName(StringView name);

        /// "@name" for a non-empty @p token (the colour is ignored), else FormatColor()
        [[nodiscard]] String FormatColorRef(const Color& color, PoolString token);
        /// Any form of ParseColor(), or "@name" with a legal token name (UIThemes::IsValidToken) whose PoolString @p pool makes. Nothing for anything else
        [[nodiscard]] Optional<ColorRef> ParseColorRef(StringView text, TokenPool pool = InternTokenName);

        /// One radius when the four corners are equal, otherwise "topLeft,topRight,bottomRight,bottomLeft"
        [[nodiscard]] String FormatCorners(const UICorners& corners);
        /// One number (all corners) or "topLeft,topRight,bottomRight,bottomLeft"; every number finite
        [[nodiscard]] Optional<UICorners> ParseCorners(StringView text);

        /// "offsetX,offsetY,blur,spread,#RRGGBBAA", or with "@name" instead of the colour for a non-empty @p colorToken
        [[nodiscard]] String FormatShadow(const UIShadowSpec& shadow, PoolString colorToken = {});
        /// "offsetX,offsetY,blur,spread,color", the colour in any form of ParseColor (so also "r,g,b,a": the first four commas split the numbers, the rest is the colour). The numbers
        /// are finite and the blur is not negative. A colour "@name" is refused unless @p colorToken is given: it gets the name and the spec's colour stays transparent (a literal
        /// colour sets it empty)
        [[nodiscard]] Optional<UIShadowSpec> ParseShadow(StringView text, PoolString* colorToken = nullptr, TokenPool pool = InternTokenName);

        /// "width,#RRGGBBAA": the outline of a text in UI units ("@name" for a non-empty @p token)
        [[nodiscard]] String FormatTextOutline(float width, const Color& color, PoolString token = {});
        /// "width,color", the colour in any form of ParseColor (the first comma splits the width, the rest is the colour); the width is finite and not negative. "@name" as the
        /// colour is refused unless @p token is given (see ParseShadow)
        [[nodiscard]] bool ParseTextOutline(StringView text, float& width, Color& color, PoolString* token = nullptr, TokenPool pool = InternTokenName);

        /// "offsetX,offsetY,#RRGGBBAA": the hard shadow of a text in UI units ("@name" for a non-empty @p token)
        [[nodiscard]] String FormatTextShadow(float offsetX, float offsetY, const Color& color, PoolString token = {});
        /// "offsetX,offsetY,color", the colour in any form of ParseColor (the first two commas split the numbers); the numbers are finite. "@name" as the colour is refused unless
        /// @p token is given (see ParseShadow)
        [[nodiscard]] bool ParseTextShadow(StringView text, float& offsetX, float& offsetY, Color& color, PoolString* token = nullptr, TokenPool pool = InternTokenName);

        /// Two hex digits of a `#RRGGBB` colour
        [[nodiscard]] Optional<unsigned char> ParseHexByte(StringView digits);

        /// One part of a `state:variable;...` list; the views borrow from the list
        struct StateVariablePart {
            StringView part;                ///< the whole part, for a message
            StringView state;               ///< before the first ':', may be empty
            Optional<StringView> variable;  ///< after it; nullopt without a ':', empty with nothing after it
        };

        /// Calls @p visit for every part between ';' that is not blank, in order, its texts trimmed of blanks, until it answers false
        void ForEachStateVariable(StringView list, FunctionRef<bool(const StateVariablePart&)> visit);

        /// A number that fills the whole text (surrounding spaces are allowed)
        [[nodiscard]] Optional<float> ParseFloat(StringView text);

        /// Like ParseFloat, but "nan", "inf" and "-inf" are refused: a number a control can compute with
        [[nodiscard]] Optional<float> ParseFiniteFloat(StringView text);

        /// ParseFiniteFloat in double precision: for a number a float would round (a count, a large currency)
        [[nodiscard]] Optional<double> ParseFiniteDouble(StringView text);

        /// Where @p value stands in @p minValue..@p maxValue: `clamp((value - minValue) / (maxValue - minValue), 0, 1)`. 0 for a range that is empty or reversed
        /// (`maxValue <= minValue`) and for any number that is not finite, so a caller never divides by zero or draws outside its rect. The one place of these rules, shared by the
        /// progress bar and the slider
        [[nodiscard]] float FractionInRange(float value, float minValue, float maxValue);

        /// The number a variable's @p text stands for, clamped to @p minValue..@p maxValue; @p minValue for an empty or malformed text, a number that is not finite and a range that is empty or
        /// reversed
        [[nodiscard]] float ValueInRange(StringView text, float minValue, float maxValue);

    }  // namespace UIText

}  // namespace BECore
