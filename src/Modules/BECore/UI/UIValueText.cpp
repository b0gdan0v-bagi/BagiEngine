#include "UIValueText.h"

#include <BECore/UI/UIThemes.h>
#include <BECore/Utils/AsciiText.h>
#include <cmath>

namespace BECore::UIText {

    namespace {

        constexpr char kPercentSign = '%';
        constexpr StringView kPixelsSuffix = "px";
        constexpr size_t kFractionPartCount = 2;
        constexpr float kPercentDivisor = 100.0f;
        constexpr size_t kRgbaPartCount = 4;
        constexpr size_t kCornerCount = 4;
        constexpr size_t kShadowNumberCount = 4;  // offsetX, offsetY, blur, spread: the colour follows
        constexpr size_t kShadowBlurIndex = 2;
        constexpr size_t kTextShadowNumberCount = 2;  // offsetX, offsetY: the colour follows
        constexpr size_t kHexRgbLength = 6;
        constexpr size_t kHexRgbaLength = 8;
        constexpr int kHexBase = 16;
        constexpr unsigned char kOpaqueAlpha = 255;
        constexpr char kTokenSign = '@';
        constexpr char kStatePartSeparator = ';';
        constexpr char kStateVariableSeparator = ':';

        /// The `#RRGGBBAA` literal of the composite attributes, whose own parts are comma separated
        String FormatHexColor(const Color& color) {
            return Format("#{:02X}{:02X}{:02X}{:02X}", static_cast<int>(color.r), static_cast<int>(color.g), static_cast<int>(color.b), static_cast<int>(color.a));
        }

        /// A colour text of a composite attribute: a literal, or a token when @p token is given. Without @p token a "@name" is refused
        bool ParseColorPart(StringView text, Color& color, PoolString* token, TokenPool pool) {
            const auto parsed = ParseColorRef(text, pool);
            if (!parsed || (!parsed->token.Empty() && !token)) {
                return false;
            }
            color = parsed->color;
            if (token) {
                *token = parsed->token;
            }
            return true;
        }

        Optional<unsigned char> ParseByte(StringView text) {
            return StringUtils::ParseNumber<unsigned char>(AsciiText::TrimBlanks(text));
        }

    }  // namespace

    Optional<unsigned char> ParseHexByte(StringView digits) {
        unsigned char value = 0;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value, kHexBase);
        if (error != std::errc{} || end != digits.data() + digits.size()) {
            return std::nullopt;
        }
        return value;
    }

    void ForEachStateVariable(StringView list, FunctionRef<bool(const StateVariablePart&)> visit) {
        for (const StringView rawPart : StringUtils::Split(list, kStatePartSeparator)) {
            const StringView part = AsciiText::TrimBlanks(rawPart);
            if (part.empty()) {
                continue;
            }
            const size_t colon = part.find(kStateVariableSeparator);
            StateVariablePart entry{part, AsciiText::TrimBlanks(part.substr(0, colon)), std::nullopt};
            if (colon != StringView::npos) {
                entry.variable = AsciiText::TrimBlanks(part.substr(colon + 1));
            }
            if (!visit(entry)) {
                return;
            }
        }
    }

    Optional<float> ParseFloat(StringView text) {
        return StringUtils::ParseNumber<float>(AsciiText::TrimBlanks(text));
    }

    Optional<float> ParseFiniteFloat(StringView text) {
        const auto value = ParseFloat(text);
        if (!value || !std::isfinite(*value)) {
            return std::nullopt;
        }
        return value;
    }

    Optional<double> ParseFiniteDouble(StringView text) {
        const auto value = StringUtils::ParseNumber<double>(AsciiText::TrimBlanks(text));
        if (!value || !std::isfinite(*value)) {
            return std::nullopt;
        }
        return value;
    }

    float FractionInRange(float value, float minValue, float maxValue) {
        if (!std::isfinite(value) || !std::isfinite(minValue) || !std::isfinite(maxValue) || maxValue <= minValue) {
            return 0.0f;
        }
        // In double: the span of two large floats overflows a float
        const double fraction = (static_cast<double>(value) - minValue) / (static_cast<double>(maxValue) - minValue);
        return static_cast<float>(std::clamp(fraction, 0.0, 1.0));
    }

    float ValueInRange(StringView text, float minValue, float maxValue) {
        const auto value = ParseFiniteFloat(text);
        if (!value || !std::isfinite(minValue) || !std::isfinite(maxValue) || maxValue <= minValue) {
            return minValue;
        }
        return std::clamp(*value, minValue, maxValue);
    }

    String FormatLength(const UILength& length) {
        return length.unit == UIUnit::Percent ? Format("{}%", length.value) : Format("{}", length.value);
    }

    Optional<UILength> ParseLength(StringView text) {
        text = AsciiText::TrimBlanks(text);
        UIUnit unit = UIUnit::Pixels;
        if (!text.empty() && text.back() == kPercentSign) {
            unit = UIUnit::Percent;
            text.remove_suffix(1);
        } else if (text.size() > kPixelsSuffix.size() && text.substr(text.size() - kPixelsSuffix.size()) == kPixelsSuffix) {
            text.remove_suffix(kPixelsSuffix.size());
        }
        const auto value = ParseFloat(text);
        if (!value) {
            return std::nullopt;
        }
        return UILength{*value, unit};
    }

    String FormatFraction2(const Vec2& value) {
        return Format("{},{}", value.x, value.y);
    }

    Optional<Vec2> ParseFraction2(StringView text) {
        const auto parts = StringUtils::Split(AsciiText::TrimBlanks(text), ',');
        if (parts.size() != kFractionPartCount) {
            return std::nullopt;
        }
        float fractions[kFractionPartCount] = {};
        for (size_t i = 0; i < kFractionPartCount; ++i) {
            StringView part = AsciiText::TrimBlanks(parts[i]);
            float divisor = 1.0f;
            if (!part.empty() && part.back() == kPercentSign) {
                part.remove_suffix(1);
                divisor = kPercentDivisor;
            }
            const auto number = ParseFiniteFloat(part);
            if (!number) {
                return std::nullopt;
            }
            fractions[i] = *number / divisor;
        }
        return Vec2{fractions[0], fractions[1]};
    }

    String FormatEdges(const UIEdges& edges) {
        if (edges.left == edges.top && edges.top == edges.right && edges.right == edges.bottom) {
            return Format("{}", edges.left);
        }
        return Format("{},{},{},{}", edges.left, edges.top, edges.right, edges.bottom);
    }

    Optional<UIEdges> ParseEdges(StringView text) {
        const auto parts = StringUtils::Split(AsciiText::TrimBlanks(text), ',');
        if (parts.size() == 1) {
            const auto all = ParseFloat(parts[0]);
            if (!all) {
                return std::nullopt;
            }
            return UIEdges{*all, *all, *all, *all};
        }
        if (parts.size() != 4) {
            return std::nullopt;
        }
        const auto left = ParseFloat(parts[0]);
        const auto top = ParseFloat(parts[1]);
        const auto right = ParseFloat(parts[2]);
        const auto bottom = ParseFloat(parts[3]);
        if (!left || !top || !right || !bottom) {
            return std::nullopt;
        }
        return UIEdges{*left, *top, *right, *bottom};
    }

    String FormatCorners(const UICorners& corners) {
        if (corners.topLeft == corners.topRight && corners.topRight == corners.bottomRight && corners.bottomRight == corners.bottomLeft) {
            return Format("{}", corners.topLeft);
        }
        return Format("{},{},{},{}", corners.topLeft, corners.topRight, corners.bottomRight, corners.bottomLeft);
    }

    Optional<UICorners> ParseCorners(StringView text) {
        const auto parts = StringUtils::Split(AsciiText::TrimBlanks(text), ',');
        if (parts.size() != 1 && parts.size() != kCornerCount) {
            return std::nullopt;
        }
        float radii[kCornerCount] = {};
        for (size_t i = 0; i < parts.size(); ++i) {
            const auto radius = ParseFiniteFloat(parts[i]);
            if (!radius) {
                return std::nullopt;
            }
            radii[i] = *radius;
        }
        return parts.size() == 1 ? UICorners::Uniform(radii[0]) : UICorners{radii[0], radii[1], radii[2], radii[3]};
    }

    String FormatShadow(const UIShadowSpec& shadow, PoolString colorToken) {
        if (!colorToken.Empty()) {
            return Format("{},{},{},{},@{}", shadow.offsetX, shadow.offsetY, shadow.blur, shadow.spread, colorToken.ToStringView());
        }
        return Format("{},{},{},{},{}", shadow.offsetX, shadow.offsetY, shadow.blur, shadow.spread, FormatHexColor(shadow.color));
    }

    Optional<UIShadowSpec> ParseShadow(StringView text, PoolString* colorToken, TokenPool pool) {
        text = AsciiText::TrimBlanks(text);
        float numbers[kShadowNumberCount] = {};
        for (float& number : numbers) {
            const size_t comma = text.find(',');
            if (comma == StringView::npos) {
                return std::nullopt;
            }
            const auto parsed = ParseFiniteFloat(text.substr(0, comma));
            if (!parsed) {
                return std::nullopt;
            }
            number = *parsed;
            text.remove_prefix(comma + 1);
        }
        Color color;
        if (numbers[kShadowBlurIndex] < 0.0f || !ParseColorPart(text, color, colorToken, pool)) {
            return std::nullopt;
        }
        return UIShadowSpec{numbers[0], numbers[1], numbers[kShadowBlurIndex], numbers[3], color};
    }

    String FormatTextOutline(float width, const Color& color, PoolString token) {
        if (!token.Empty()) {
            return Format("{},@{}", width, token.ToStringView());
        }
        return Format("{},{}", width, FormatHexColor(color));
    }

    bool ParseTextOutline(StringView text, float& width, Color& color, PoolString* token, TokenPool pool) {
        text = AsciiText::TrimBlanks(text);
        const size_t comma = text.find(',');
        if (comma == StringView::npos) {
            return false;
        }
        const auto parsedWidth = ParseFiniteFloat(text.substr(0, comma));
        Color parsedColor;
        if (!parsedWidth || *parsedWidth < 0.0f || !ParseColorPart(text.substr(comma + 1), parsedColor, token, pool)) {
            return false;
        }
        width = *parsedWidth;
        color = parsedColor;
        return true;
    }

    String FormatTextShadow(float offsetX, float offsetY, const Color& color, PoolString token) {
        if (!token.Empty()) {
            return Format("{},{},@{}", offsetX, offsetY, token.ToStringView());
        }
        return Format("{},{},{}", offsetX, offsetY, FormatHexColor(color));
    }

    bool ParseTextShadow(StringView text, float& offsetX, float& offsetY, Color& color, PoolString* token, TokenPool pool) {
        text = AsciiText::TrimBlanks(text);
        float numbers[kTextShadowNumberCount] = {};
        for (float& number : numbers) {
            const size_t comma = text.find(',');
            if (comma == StringView::npos) {
                return false;
            }
            const auto parsed = ParseFiniteFloat(text.substr(0, comma));
            if (!parsed) {
                return false;
            }
            number = *parsed;
            text.remove_prefix(comma + 1);
        }
        Color parsedColor;
        if (!ParseColorPart(text, parsedColor, token, pool)) {
            return false;
        }
        offsetX = numbers[0];
        offsetY = numbers[1];
        color = parsedColor;
        return true;
    }

    String FormatColor(const Color& color) {
        return Format("{},{},{},{}", static_cast<int>(color.r), static_cast<int>(color.g), static_cast<int>(color.b), static_cast<int>(color.a));
    }

    Optional<Color> ParseColor(StringView text) {
        text = AsciiText::TrimBlanks(text);
        if (!text.empty() && text.front() == '#') {
            text.remove_prefix(1);
            if (text.size() != kHexRgbLength && text.size() != kHexRgbaLength) {
                return std::nullopt;
            }
            const auto r = ParseHexByte(text.substr(0, 2));
            const auto g = ParseHexByte(text.substr(2, 2));
            const auto b = ParseHexByte(text.substr(4, 2));
            const auto a = text.size() == kHexRgbaLength ? ParseHexByte(text.substr(6, 2)) : Optional<unsigned char>{kOpaqueAlpha};
            if (!r || !g || !b || !a) {
                return std::nullopt;
            }
            return Color{*r, *g, *b, *a};
        }
        const auto parts = StringUtils::Split(text, ',');
        if (parts.size() != kRgbaPartCount) {
            return std::nullopt;
        }
        const auto r = ParseByte(parts[0]);
        const auto g = ParseByte(parts[1]);
        const auto b = ParseByte(parts[2]);
        const auto a = ParseByte(parts[3]);
        if (!r || !g || !b || !a) {
            return std::nullopt;
        }
        return Color{*r, *g, *b, *a};
    }

    String FormatColorRef(const Color& color, PoolString token) {
        if (!token.Empty()) {
            return Format("@{}", token.ToStringView());
        }
        return FormatColor(color);
    }

    Optional<PoolString> InternTokenName(StringView name) {
        return PoolString::Intern(name);
    }

    Optional<ColorRef> ParseColorRef(StringView text, TokenPool pool) {
        text = AsciiText::TrimBlanks(text);
        if (!text.empty() && text.front() == kTokenSign) {
            const StringView name = text.substr(1);
            if (!UIThemes::IsValidToken(name)) {
                return std::nullopt;
            }
            const Optional<PoolString> token = pool(name);
            if (!token) {
                return std::nullopt;
            }
            return ColorRef{Color{}, *token};
        }
        const auto color = ParseColor(text);
        if (!color) {
            return std::nullopt;
        }
        return ColorRef{*color, PoolString{}};
    }

}  // namespace BECore::UIText
