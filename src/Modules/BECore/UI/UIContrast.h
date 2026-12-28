#pragma once

#include <BECore/Math/Color.h>

namespace BECore {

    /// The least contrast ratio WCAG 2.x asks of body text (level AA) and of large text (level AA)
    inline constexpr float kWcagAa = 4.5f;
    [[deprecated("unused by the engine, removed in the next major release")]] inline constexpr float kWcagAaLarge = 3.0f;

    /// The WCAG 2.x relative luminance of the channels of @p color, 0 (black) to 1 (white). The alpha is not read: a translucent colour is composited by WcagContrastRatio()
    [[nodiscard]] float RelativeLuminance(const Color& color);

    /**
     * @brief The WCAG 2.x contrast ratio of @p text drawn on @p plate, 1 (the same colour) to 21 (black and white); the order of the two colours does not change it.
     *
     * WCAG has no rule for a translucent colour, so this one is fixed here: a @p plate with alpha under 255 is composited on black (a theme file does not know what is behind a
     * plate), then a @p text with alpha under 255 is composited on that plate, in the 0..255 channel values.
     *
     * The name carries `Wcag` because a game's own `ContrastRatio(Color, Color)` helper would otherwise be ambiguous with this one through argument-dependent lookup.
     */
    [[nodiscard]] float WcagContrastRatio(const Color& text, const Color& plate);

}  // namespace BECore
