#include "UIContrast.h"

#include <cmath>

namespace BECore {

    namespace {

        constexpr float kChannelMax = 255.0f;
        // The sRGB transfer curve as WCAG 2.x writes it
        constexpr float kLinearThreshold = 0.03928f;
        constexpr float kLinearDivisor = 12.92f;
        constexpr float kGammaOffset = 0.055f;
        constexpr float kGammaScale = 1.055f;
        constexpr float kGamma = 2.4f;
        constexpr float kLuminanceRed = 0.2126f;
        constexpr float kLuminanceGreen = 0.7152f;
        constexpr float kLuminanceBlue = 0.0722f;
        constexpr float kRatioOffset = 0.05f;

        struct Rgb {
            float r;
            float g;
            float b;
        };

        float Linear(float channel) {
            const float value = channel / kChannelMax;
            return value <= kLinearThreshold ? value / kLinearDivisor : std::pow((value + kGammaOffset) / kGammaScale, kGamma);
        }

        float Luminance(const Rgb& color) {
            return kLuminanceRed * Linear(color.r) + kLuminanceGreen * Linear(color.g) + kLuminanceBlue * Linear(color.b);
        }

        /// @p color over @p backdrop by its alpha
        Rgb Composite(const Color& color, const Rgb& backdrop) {
            const float alpha = static_cast<float>(color.a) / kChannelMax;
            return {static_cast<float>(color.r) * alpha + backdrop.r * (1.0f - alpha), static_cast<float>(color.g) * alpha + backdrop.g * (1.0f - alpha),
                    static_cast<float>(color.b) * alpha + backdrop.b * (1.0f - alpha)};
        }

    }  // namespace

    float RelativeLuminance(const Color& color) {
        return Luminance({static_cast<float>(color.r), static_cast<float>(color.g), static_cast<float>(color.b)});
    }

    float WcagContrastRatio(const Color& text, const Color& plate) {
        const Rgb plateOnBlack = Composite(plate, Rgb{0.0f, 0.0f, 0.0f});
        const float first = Luminance(Composite(text, plateOnBlack));
        const float second = Luminance(plateOnBlack);
        return (std::max(first, second) + kRatioOffset) / (std::min(first, second) + kRatioOffset);
    }

}  // namespace BECore
