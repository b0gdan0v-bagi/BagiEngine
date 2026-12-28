#include "UIWebProperties.h"

#include <BECore/UI/UIValueText.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore::UIWebDetail {

    namespace {

        constexpr size_t kBoxValueMax = 4;
        constexpr int kFontWeightBold = 700;
        constexpr float kFontWeightMin = 100.0f;
        constexpr float kFontWeightMax = 900.0f;
        constexpr float kFontWeightStep = 100.0f;
        constexpr size_t kTextShadowMinNumbers = 2;  // offsetX, offsetY
        constexpr size_t kTextShadowMaxNumbers = 3;  // ... and the blur
        constexpr size_t kTextShadowBlurIndex = 2;
        constexpr float kMillisecondsToSeconds = 0.001f;
        constexpr float kPercentToFraction = 0.01f;

        /// A CSS time: `.2s` or `200ms`, not negative
        Optional<float> ParseTime(StringView text) {
            const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(text));
            float scale = 1.0f;
            StringView number = lower;
            if (number.size() > 2 && number.substr(number.size() - 2) == "ms") {
                number.remove_suffix(2);
                scale = kMillisecondsToSeconds;
            } else if (number.size() > 1 && number.back() == 's') {
                number.remove_suffix(1);
            } else {
                return std::nullopt;
            }
            const auto value = UIText::ParseFiniteFloat(number);
            if (!value || *value < 0.0f) {
                return std::nullopt;
            }
            return *value * scale;
        }

        /// The CSS easings the engine has a curve for: `ease` is the quadratic in-out, the others the quadratic or the line
        Optional<EaseType> ParseEase(StringView word) {
            static const Pair<StringView, EaseType> kNames[] = {
                {"linear", EaseType::Linear}, {"ease", EaseType::QuadInOut}, {"ease-in", EaseType::QuadIn}, {"ease-out", EaseType::QuadOut}, {"ease-in-out", EaseType::QuadInOut}};
            for (const auto& [name, ease] : kNames) {
                if (word == name) {
                    return ease;
                }
            }
            return std::nullopt;
        }

        /// `opacity`: a number or a percentage, 0 to 1
        bool ParseOpacity(StringView value, Optional<float>& out) {
            StringView text = UIWebText::TrimSpace(value);
            float scale = 1.0f;
            if (!text.empty() && text.back() == '%') {
                text.remove_suffix(1);
                scale = kPercentToFraction;
            }
            const auto number = UIText::ParseFiniteFloat(text);
            if (!number) {
                return false;
            }
            const float opacity = *number * scale;
            if (opacity < 0.0f || opacity > 1.0f) {
                return false;
            }
            out = opacity;
            return true;
        }

        /// Adds @p text to the note of a declaration
        void AddNote(Resolved& r, StringView text) {
            if (!r.note.empty()) {
                r.note += "; ";
            }
            r.note += String(text);
        }

        /// `transition`: `<property> <time> [<easing>] [<delay>]` entries, comma separated. A delay, an easing the engine has no curve for and a property it does not animate are
        /// noted and left out; the declaration is not understood when no entry is
        bool ParseTransition(Resolved& r, StringView value) {
            if (AsciiText::ToLowerString(UIWebText::TrimSpace(value)) == "none") {
                r.transition.reset();
                return true;
            }
            TransitionValue parsed;
            bool any = false;
            bool easeSet = false;
            for (const StringView entry : UIWebText::SplitTopLevel(value, ',')) {
                Optional<float> duration;
                Optional<float> delay;
                Optional<EaseType> ease;
                String property;
                bool understood = true;
                for (const StringView word : UIWebText::SplitWords(entry)) {
                    const String lower = AsciiText::ToLowerString(word);
                    if (const auto time = ParseTime(lower)) {
                        (duration ? delay : duration) = *time;
                    } else if (const auto curve = ParseEase(lower)) {
                        ease = curve;
                    } else if (property.empty() && !lower.empty() && (std::isalpha(static_cast<unsigned char>(lower[0])) != 0)) {
                        property = lower;
                    } else {
                        understood = false;
                    }
                }
                if (property.empty()) {
                    property = "all";  // CSS: no property is all of them
                }
                Optional<float>* target = property == "opacity"                                                     ? &parsed.fade
                                          : property == "transform"                                                 ? &parsed.transform
                                          : IsOneOf(property, {"background-color", "color", "border-color", "all"}) ? &parsed.state
                                                                                                                    : nullptr;
                // The colour properties share the one state duration; the others are named once
                const bool repeated = target != nullptr && *target && target != &parsed.state;
                if (!understood || !duration || target == nullptr || repeated) {
                    AddNote(r, Format("'{}' is not supported: left out", UIText::Excerpt(entry).c_str()));
                    continue;
                }
                any = true;
                if (target == &parsed.transform && !parsed.fade) {
                    parsed.transformFirst = true;
                }
                if (target == &parsed.state && *target && **target != *duration) {
                    AddNote(r, "the colours of a state share one duration: the first is used");
                } else {
                    *target = *duration;
                }
                if (delay && *delay != 0.0f) {
                    AddNote(r, "a transition delay is not supported: left out");
                }
                if (ease && target != &parsed.state) {
                    if (easeSet && parsed.ease != *ease) {
                        AddNote(r, "fade and slide share one easing: the first is used");
                    } else {
                        parsed.ease = *ease;
                        easeSet = true;
                    }
                }
            }
            if (!any) {
                r.note.clear();
                return false;
            }
            if (parsed.fade && parsed.transform && *parsed.fade != *parsed.transform) {
                AddNote(r, "fade and slide share one duration: the first is used");
            }
            r.transition = parsed;
            return true;
        }

        bool ParseOffset(StringView value, Optional<float>& out) {
            if (AsciiText::ToLowerString(value) == "auto") {
                out.reset();
                return true;
            }
            const auto pixels = UIWebText::ParsePixels(value);
            if (!pixels) {
                return false;
            }
            out = *pixels;
            return true;
        }

        bool ParseSize(StringView value, Optional<UILength>& out) {
            const String lower = AsciiText::ToLowerString(value);
            if (lower == "auto" || lower == "none") {
                out.reset();
                return true;
            }
            const auto length = UIText::ParseLength(value);
            if (!length || !std::isfinite(length->value)) {
                return false;
            }
            out = *length;
            return true;
        }

        /// The one to four values of a CSS box shorthand (top right bottom left) as edges
        Optional<UIEdges> ParseBox(StringView value) {
            const auto words = UIWebText::SplitWords(value);
            if (words.empty() || words.size() > kBoxValueMax) {
                return std::nullopt;
            }
            float numbers[kBoxValueMax] = {};
            for (size_t i = 0; i < words.size(); ++i) {
                const auto pixels = UIWebText::ParsePixels(words[i]);
                if (!pixels) {
                    return std::nullopt;
                }
                numbers[i] = *pixels;
            }
            float top = numbers[0];
            float right = words.size() > 1 ? numbers[1] : top;
            float bottom = words.size() > 2 ? numbers[2] : top;
            float left = words.size() > 3 ? numbers[3] : right;
            return UIEdges{left, top, right, bottom};
        }

        /// "top-left" to "TopLeft"; empty when it is not an anchor name
        String AnchorName(StringView value) {
            static const Pair<StringView, const char*> kNames[] = {
                {"top-left", "TopLeft"},       {"top", "Top"},       {"top-right", "TopRight"},       {"left", "Left"},      {"center", "Center"}, {"right", "Right"},
                {"bottom-left", "BottomLeft"}, {"bottom", "Bottom"}, {"bottom-right", "BottomRight"}, {"stretch", "Stretch"}};
            const String lower = AsciiText::ToLowerString(value);
            for (const auto& [css, name] : kNames) {
                if (lower == css) {
                    return name;
                }
            }
            return {};
        }

        /// `flex`: the first number is the grow factor (`1`, `1 1 0`, `2 0 100px`); `auto` is 1, `none` is 0
        bool ParseFlexGrow(StringView value, Optional<float>& out) {
            const String lower = AsciiText::ToLowerString(value);
            if (lower == "none") {
                out = 0.0f;
                return true;
            }
            if (lower == "auto") {
                out = 1.0f;
                return true;
            }
            const auto words = UIWebText::SplitWords(value);
            if (words.empty()) {
                return false;
            }
            const auto grow = UIText::ParseFiniteFloat(words[0]);
            if (!grow) {
                return false;
            }
            out = *grow;
            return true;
        }

        /// Whether a valid `flex` value gives a basis other than zero and `auto`: the word with a unit, or the third one
        bool HasFlexBasis(StringView value) {
            const auto words = UIWebText::SplitWords(value);
            if (words.size() < 2 || (words.size() == 2 && UIText::ParseFiniteFloat(words[1]))) {
                return false;
            }
            const String basis = AsciiText::ToLowerString(words.back());
            return basis != "0" && basis != "0px" && basis != "0%" && basis != "auto";
        }

        /// A radius of one corner (`border-top-left-radius`...): one px length, the other corners stay as they are
        bool SetCorner(Resolved& r, StringView value, float UICorners::* corner) {
            if (UIWebText::SplitWords(value).size() != 1) {
                return false;
            }
            const auto radius = UIWebText::ParseCornerRadii(value);
            if (!radius) {
                return false;
            }
            UICorners corners = r.cornerRadius.value_or(UICorners{});
            corners.*corner = radius->topLeft;
            r.cornerRadius = corners;
            return true;
        }

        /// A border width: one px length, not negative
        Optional<float> ParseBorderWidth(StringView value) {
            const auto width = UIWebText::ParsePixels(value);
            if (!width || *width < 0.0f) {
                return std::nullopt;
            }
            return width;
        }

        /// One word of a `background` or `background-image`: a `url()` or a `linear-gradient()`, which go into @p parsed
        bool ParseImageWord(StringView word, Resolved& parsed) {
            if (const auto url = UIWebText::ParseUrl(word)) {
                parsed.sprite = *url;
                return true;
            }
            if (const auto gradient = UIWebText::ParseLinearGradient(word)) {
                parsed.gradient = *gradient;
                return true;
            }
            return false;
        }

        bool ParseColorInto(StringView value, Optional<UIColor>& out) {
            const auto color = UIWebText::ParseColor(value);
            if (color) {
                out = *color;
            }
            return color.has_value();
        }

        Optional<OverflowMode> ParseOverflow(StringView value) {
            const String lower = AsciiText::ToLowerString(value);
            if (lower == "visible") {
                return OverflowMode::Visible;
            }
            if (lower == "auto" || lower == "scroll") {
                return OverflowMode::Scroll;
            }
            if (lower == "hidden") {
                return OverflowMode::Hidden;
            }
            return std::nullopt;
        }

        using Handler = bool (*)(Resolved&, StringView);

        struct PropertyHandler {
            StringView name;
            Handler handler;
        };

        // A handler changes the Resolved only when it understands the value
        const PropertyHandler kPropertyHandlers[] = {
            {"display",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "none") {
                     r.displayNone = true;
                 } else if (lower == "flex" || lower == "inline-flex") {
                     r.displayNone = false;
                     r.flex = true;
                 } else if (IsOneOf(lower, {"block", "inline", "inline-block", "flow-root", "contents"})) {
                     r.displayNone = false;
                     r.flex = false;
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"visibility",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower != "visible" && lower != "hidden") {
                     return false;
                 }
                 r.visibilityHidden = lower == "hidden";
                 return true;
             }},
            {"left", [](Resolved& r, StringView v) { return ParseOffset(v, r.left); }},
            {"right", [](Resolved& r, StringView v) { return ParseOffset(v, r.right); }},
            {"top", [](Resolved& r, StringView v) { return ParseOffset(v, r.top); }},
            {"bottom", [](Resolved& r, StringView v) { return ParseOffset(v, r.bottom); }},
            {"inset",
             [](Resolved& r, StringView v) {
                 const auto box = ParseBox(v);
                 if (!box) {
                     return false;
                 }
                 r.left = box->left;
                 r.top = box->top;
                 r.right = box->right;
                 r.bottom = box->bottom;
                 return true;
             }},
            {"anchor",
             [](Resolved& r, StringView v) {
                 String name = AnchorName(v);
                 if (name.empty()) {
                     return false;
                 }
                 r.anchor = std::move(name);
                 return true;
             }},
            {"width", [](Resolved& r, StringView v) { return ParseSize(v, r.width); }},
            {"height", [](Resolved& r, StringView v) { return ParseSize(v, r.height); }},
            {"min-width", [](Resolved& r, StringView v) { return ParseSize(v, r.minWidth); }},
            {"max-width", [](Resolved& r, StringView v) { return ParseSize(v, r.maxWidth); }},
            {"min-height", [](Resolved& r, StringView v) { return ParseSize(v, r.minHeight); }},
            {"max-height", [](Resolved& r, StringView v) { return ParseSize(v, r.maxHeight); }},
            {"aspect-ratio",
             [](Resolved& r, StringView v) {
                 if (AsciiText::ToLowerString(v) == "auto") {
                     r.aspectRatio.reset();
                     return true;
                 }
                 const size_t slash = v.find('/');
                 const auto numerator = UIText::ParseFiniteFloat(slash == StringView::npos ? v : v.substr(0, slash));
                 const auto denominator = slash == StringView::npos ? Optional<float>{1.0f} : UIText::ParseFiniteFloat(v.substr(slash + 1));
                 if (!numerator || !denominator || *denominator <= 0.0f || *numerator <= 0.0f) {
                     return false;
                 }
                 r.aspectRatio = *numerator / *denominator;
                 return true;
             }},
            {"object-fit",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (!IsOneOf(lower, {"contain", "cover", "fill", "none", "scale-down"})) {
                     return false;
                 }
                 r.objectFit = lower;
                 return true;
             }},
            {"margin",
             [](Resolved& r, StringView v) {
                 const auto box = ParseBox(v);
                 if (!box) {
                     return false;
                 }
                 r.margin = *box;
                 return true;
             }},
            {"padding",
             [](Resolved& r, StringView v) {
                 const auto box = ParseBox(v);
                 if (!box) {
                     return false;
                 }
                 r.padding = *box;
                 return true;
             }},
            {"gap",
             [](Resolved& r, StringView v) {
                 // `gap: row column`: a stack has one spacing, so the two must agree
                 const auto words = UIWebText::SplitWords(v);
                 if (words.empty() || words.size() > 2) {
                     return false;
                 }
                 const auto first = UIWebText::ParsePixels(words[0]);
                 const auto second = words.size() == 2 ? UIWebText::ParsePixels(words[1]) : first;
                 if (!first || !second || *first != *second) {
                     return false;
                 }
                 r.gap = *first;
                 return true;
             }},
            {"row-gap",
             [](Resolved& r, StringView v) {
                 const auto pixels = UIWebText::ParsePixels(v);
                 if (pixels) {
                     r.gap = *pixels;
                 }
                 return pixels.has_value();
             }},
            {"column-gap",
             [](Resolved& r, StringView v) {
                 const auto pixels = UIWebText::ParsePixels(v);
                 if (pixels) {
                     r.gap = *pixels;
                 }
                 return pixels.has_value();
             }},
            {"flex",
             [](Resolved& r, StringView v) {
                 if (!ParseFlexGrow(v, r.flexGrow)) {
                     return false;
                 }
                 if (HasFlexBasis(v)) {
                     AddNote(r, "the basis of flex is not supported: only the grow factor applies");
                 }
                 return true;
             }},
            {"flex-grow", [](Resolved& r, StringView v) { return ParseFlexGrow(v, r.flexGrow); }},
            {"flex-direction",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "row") {
                     r.flexDirection = "Horizontal";
                 } else if (lower == "column") {
                     r.flexDirection = "Vertical";
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"flex-wrap",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower != "wrap" && lower != "nowrap") {
                     return false;
                 }
                 r.wrapChildren = lower == "wrap";
                 return true;
             }},
            {"align-items",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "flex-start" || lower == "start") {
                     r.alignItems = "Start";
                 } else if (lower == "center") {
                     r.alignItems = "Center";
                 } else if (lower == "flex-end" || lower == "end") {
                     r.alignItems = "End";
                 } else if (lower == "stretch") {
                     r.alignItems = "Stretch";
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"background-color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.background = *color;
                 }
                 return color.has_value();
             }},
            {"background-image",
             [](Resolved& r, StringView v) {
                 // The image layers are replaced as a whole, as in CSS: a url, a linear-gradient or both (the sprite is drawn over the gradient), `none` for neither
                 Resolved parsed;
                 const auto words = UIWebText::SplitWords(v);
                 if (words.empty()) {
                     return false;
                 }
                 for (const StringView word : words) {
                     if (AsciiText::ToLowerString(word) != "none" && !ParseImageWord(word, parsed)) {
                         return false;
                     }
                 }
                 r.sprite = parsed.sprite;
                 r.gradient = parsed.gradient;
                 return true;
             }},
            {"background",
             [](Resolved& r, StringView v) {
                 // A color, a url and a linear-gradient, in any order; the repeat and position words that mean nothing here are skipped
                 Resolved parsed;
                 for (const StringView word : UIWebText::SplitWords(v)) {
                     const String lower = AsciiText::ToLowerString(word);
                     if (lower == "none" || lower == "no-repeat" || lower == "center") {
                         continue;
                     }
                     if (ParseImageWord(word, parsed)) {
                         continue;
                     }
                     if (const auto color = UIWebText::ParseColor(word)) {
                         parsed.background = *color;
                     } else {
                         return false;
                     }
                 }
                 // The shorthand resets what it does not name
                 r.background = parsed.background ? parsed.background : Optional<UIColor>{Color{0, 0, 0, 0}};
                 r.sprite = parsed.sprite;
                 r.gradient = parsed.gradient;
                 return true;
             }},
            {"border-radius",
             [](Resolved& r, StringView v) {
                 const auto corners = UIWebText::ParseCornerRadii(v);
                 if (corners) {
                     r.cornerRadius = *corners;
                 }
                 return corners.has_value();
             }},
            {"border-top-left-radius", [](Resolved& r, StringView v) { return SetCorner(r, v, &UICorners::topLeft); }},
            {"border-top-right-radius", [](Resolved& r, StringView v) { return SetCorner(r, v, &UICorners::topRight); }},
            {"border-bottom-right-radius", [](Resolved& r, StringView v) { return SetCorner(r, v, &UICorners::bottomRight); }},
            {"border-bottom-left-radius", [](Resolved& r, StringView v) { return SetCorner(r, v, &UICorners::bottomLeft); }},
            {"border",
             [](Resolved& r, StringView v) {
                 // The shorthand sets all three parts: `none` is no border
                 const auto border = UIWebText::ParseBorder(v);
                 if (!border) {
                     return false;
                 }
                 r.borderHidden = false;
                 r.borderWidth = border->width;
                 r.borderColor = border->none ? Optional<UIColor>{} : Optional<UIColor>{border->color};
                 return true;
             }},
            {"border-width",
             [](Resolved& r, StringView v) {
                 const auto width = ParseBorderWidth(v);
                 if (width) {
                     r.borderWidth = *width;
                 }
                 return width.has_value();
             }},
            {"border-color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.borderColor = *color;
                 }
                 return color.has_value();
             }},
            {"border-style",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(v));
                 if (lower != "solid" && lower != "none") {
                     return false;
                 }
                 r.borderHidden = lower == "none";
                 return true;
             }},
            {"box-shadow",
             [](Resolved& r, StringView v) {
                 const auto shadows = UIWebText::ParseBoxShadows(v);
                 if (shadows) {
                     r.shadows = *shadows;
                 }
                 return shadows.has_value();
             }},
            {"border-image-slice",
             [](Resolved& r, StringView v) {
                 // Plain numbers in pixels of the sprite (CSS says "pixels" for a bare number); `fill` is the only keyword and is the behavior of a sliced panel anyway
                 String cleaned;
                 for (const StringView word : UIWebText::SplitWords(v)) {
                     if (AsciiText::ToLowerString(word) == "fill") {
                         continue;
                     }
                     cleaned.append(word.data(), word.size());
                     cleaned.push_back(' ');
                 }
                 const auto box = ParseBox(cleaned);
                 if (!box) {
                     return false;
                 }
                 r.slice = *box;
                 return true;
             }},
            {"pointer-events",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "none") {
                     r.pointerEvents = false;
                 } else if (lower == "auto" || lower == "all") {
                     r.pointerEvents = true;
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"overflow",
             [](Resolved& r, StringView v) {
                 const auto mode = ParseOverflow(v);
                 if (mode) {
                     r.overflow = *mode;
                     r.overflowX.reset();
                     r.overflowY.reset();
                 }
                 return mode.has_value();
             }},
            {"overflow-x",
             [](Resolved& r, StringView v) {
                 const auto mode = ParseOverflow(v);
                 if (mode) {
                     r.overflowX = *mode;
                 }
                 return mode.has_value();
             }},
            {"overflow-y",
             [](Resolved& r, StringView v) {
                 const auto mode = ParseOverflow(v);
                 if (mode) {
                     r.overflowY = *mode;
                 }
                 return mode.has_value();
             }},
            {"-be-scroll-snap",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "none") {
                     r.scrollSnap = UIScrollSnap::None;
                 } else if (lower == "start") {
                     r.scrollSnap = UIScrollSnap::Start;
                 } else if (lower == "center") {
                     r.scrollSnap = UIScrollSnap::Center;
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"-be-scroll-bar",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "auto") {
                     r.scrollBar = UIScrollBarMode::Auto;
                 } else if (lower == "always") {
                     r.scrollBar = UIScrollBarMode::Always;
                 } else if (lower == "never") {
                     r.scrollBar = UIScrollBarMode::Never;
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"opacity", [](Resolved& r, StringView v) { return ParseOpacity(v, r.opacity); }},
            {"transition", [](Resolved& r, StringView v) { return ParseTransition(r, v); }},
            {"-be-transition-scale",
             [](Resolved& r, StringView v) {
                 const auto scale = UIText::ParseFiniteFloat(UIWebText::TrimSpace(v));
                 if (!scale || *scale < 0.0f) {
                     return false;
                 }
                 r.transitionScale = *scale;
                 return true;
             }},
            {"-be-transition-slide",
             [](Resolved& r, StringView v) {
                 const auto words = UIWebText::SplitWords(v);
                 if (words.size() != 2) {
                     return false;
                 }
                 const auto x = UIWebText::ParsePixels(words[0]);
                 const auto y = UIWebText::ParsePixels(words[1]);
                 if (!x || !y) {
                     return false;
                 }
                 r.transitionSlide = MakePair(*x, *y);
                 return true;
             }},
            {"-be-transition-input",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(v));
                 if (lower != "allow" && lower != "block") {
                     return false;
                 }
                 r.transitionInput = lower == "allow";
                 return true;
             }},
            {"color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.textColor = *color;
                 }
                 return color.has_value();
             }},
            {"font-size",
             [](Resolved& r, StringView v) {
                 const auto pixels = UIWebText::ParsePixels(v);
                 if (!pixels || *pixels <= 0.0f) {
                     return false;
                 }
                 r.fontSize = *pixels;
                 return true;
             }},
            {"font-family",
             [](Resolved& r, StringView v) {
                 // A path to a font file is `font`, a generic family is the default font, any other name is a family of the table of TextConfig.xml
                 const auto families = UIWebText::SplitTopLevel(v, ',');
                 StringView first = families.empty() ? StringView() : families[0];
                 if (first.size() >= 2 && (first.front() == '"' || first.front() == '\'') && first.back() == first.front()) {
                     first = first.substr(1, first.size() - 2);
                 }
                 if (first.empty()) {
                     return false;
                 }
                 r.fontPath.clear();
                 r.fontFamily.clear();
                 if (first.find('/') != StringView::npos || first.find('.') != StringView::npos) {
                     r.fontPath = String(first);
                 } else if (!IsOneOf(AsciiText::ToLowerString(first), {"sans-serif", "serif", "monospace", "system-ui", "cursive", "fantasy"})) {
                     r.fontFamily = String(first);
                 }
                 return true;
             }},
            {"font-weight",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(v));
                 if (lower == "normal") {
                     r.fontWeight = kFontWeightNormal;
                 } else if (lower == "bold") {
                     r.fontWeight = kFontWeightBold;
                 } else {
                     // `bolder` and `lighter` depend on the parent's weight, which a label has no way to say
                     const auto number = UIText::ParseFiniteFloat(lower);
                     if (!number || *number < kFontWeightMin || *number > kFontWeightMax || std::fmod(*number, kFontWeightStep) != 0.0f) {
                         return false;
                     }
                     r.fontWeight = static_cast<int>(*number);
                 }
                 return true;
             }},
            {"text-shadow",
             [](Resolved& r, StringView v) {
                 if (AsciiText::ToLowerString(UIWebText::TrimSpace(v)) == "none") {
                     r.textShadow.reset();
                     return true;
                 }
                 // `<x> <y> [blur] <color>`, the colour first or last; the engine draws one hard shadow
                 const auto shadows = UIWebText::SplitTopLevel(v, ',');
                 if (shadows.empty()) {
                     return false;
                 }
                 float numbers[kTextShadowMaxNumbers] = {};
                 size_t numberCount = 0;
                 Optional<UIColor> color;
                 for (const StringView word : UIWebText::SplitWords(shadows[0])) {
                     if (const auto pixels = UIWebText::ParsePixels(word)) {
                         if (numberCount == kTextShadowMaxNumbers) {
                             return false;
                         }
                         numbers[numberCount++] = *pixels;
                     } else if (const auto parsed = UIWebText::ParseColor(word); parsed && !color) {
                         color = *parsed;
                     } else {
                         return false;
                     }
                 }
                 const bool hasBlur = numberCount == kTextShadowMaxNumbers;
                 if (!color || numberCount < kTextShadowMinNumbers || (hasBlur && numbers[kTextShadowBlurIndex] < 0.0f)) {
                     return false;
                 }
                 r.textShadow = TextShadowValue{numbers[0], numbers[1], *color};
                 if (hasBlur && numbers[kTextShadowBlurIndex] != 0.0f) {
                     r.note = "text-shadow blur is not drawn: the shadow is a hard copy of the text";
                 } else if (shadows.size() > 1) {
                     r.note = "only the first of several text shadows is used";
                 }
                 return true;
             }},
            {"-be-text-outline",
             [](Resolved& r, StringView v) {
                 if (AsciiText::ToLowerString(UIWebText::TrimSpace(v)) == "none") {
                     r.textOutline.reset();
                     return true;
                 }
                 // `<width> <color>`, the colour first or last
                 const auto words = UIWebText::SplitWords(v);
                 if (words.size() != 2) {
                     return false;
                 }
                 const bool widthFirst = UIWebText::ParsePixels(words[0]).has_value();
                 const auto width = UIWebText::ParsePixels(words[widthFirst ? 0 : 1]);
                 const auto color = UIWebText::ParseColor(words[widthFirst ? 1 : 0]);
                 if (!width || !color || *width < 0.0f) {
                     return false;
                 }
                 r.textOutline = TextOutlineValue{*width, *color};
                 return true;
             }},
            {"text-align",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "left" || lower == "start") {
                     r.textAlign = "Left";
                 } else if (lower == "center") {
                     r.textAlign = "Center";
                 } else if (lower == "right" || lower == "end") {
                     r.textAlign = "Right";
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"vertical-align",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "top") {
                     r.verticalAlign = "Top";
                 } else if (lower == "middle") {
                     r.verticalAlign = "Center";
                 } else if (lower == "bottom") {
                     r.verticalAlign = "Bottom";
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"text-overflow",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower == "ellipsis") {
                     r.textOverflow = "Ellipsis";
                 } else if (lower == "clip") {
                     r.textOverflow = "Clip";
                 } else {
                     return false;
                 }
                 return true;
             }},
            {"-be-text-fit",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower != "shrink" && lower != "none") {
                     return false;
                 }
                 r.textFit = lower == "shrink";
                 return true;
             }},
            {"-be-min-font-size",
             [](Resolved& r, StringView v) {
                 const auto pixels = UIWebText::ParsePixels(v);
                 if (!pixels || *pixels <= 0.0f) {
                     return false;
                 }
                 r.minFontSize = *pixels;
                 return true;
             }},
            {"-be-highlight",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.highlight = *color;
                 }
                 return color.has_value();
             }},
            {"-be-shape",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(v));
                 if (lower != "square" && lower != "round") {
                     return false;
                 }
                 r.partShape = lower == "round" ? UIPartShape::Round : UIPartShape::Square;
                 return true;
             }},
            {"-be-track-color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.trackColor = *color;
                 }
                 return color.has_value();
             }},
            {"-be-fill-color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.fillColor = *color;
                 }
                 return color.has_value();
             }},
            {"-be-thumb-color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.thumbColor = *color;
                 }
                 return color.has_value();
             }},
            {"-be-icon-color",
             [](Resolved& r, StringView v) {
                 const auto color = UIWebText::ParseColor(v);
                 if (color) {
                     r.iconColor = *color;
                 }
                 return color.has_value();
             }},
            {"-be-badge-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.badgeColor); }},
            {"-be-dim-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.dimColor); }},
            {"caret-color",
             [](Resolved& r, StringView v) {
                 if (AsciiText::ToLowerString(UIWebText::TrimSpace(v)) == "auto") {
                     r.caretColor.reset();
                     return true;
                 }
                 return ParseColorInto(v, r.caretColor);
             }},
            {"-be-placeholder-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.placeholderColor); }},
            {"-be-selection-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.selectionColor); }},
            {"-be-focus-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.focusColor); }},
            {"-be-axis-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.axisColor); }},
            {"-be-grid-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.gridColor); }},
            {"-be-low-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.lowColor); }},
            {"-be-high-color", [](Resolved& r, StringView v) { return ParseColorInto(v, r.highColor); }},
            {"white-space",
             [](Resolved& r, StringView v) {
                 const String lower = AsciiText::ToLowerString(v);
                 if (lower != "normal" && lower != "nowrap") {
                     return false;
                 }
                 r.wrapText = lower == "normal";
                 return true;
             }},
            {"line-height",
             [](Resolved& r, StringView v) {
                 if (AsciiText::ToLowerString(v) == "normal") {
                     r.lineHeightRatio = 1.0f;
                     r.lineHeightPixels.reset();
                     return true;
                 }
                 const StringView trimmed = UIWebText::TrimSpace(v);
                 if (trimmed.size() > 2 && trimmed.substr(trimmed.size() - 2) == "px") {
                     const auto pixels = UIWebText::ParsePixels(trimmed);
                     if (!pixels || *pixels <= 0.0f) {
                         return false;
                     }
                     r.lineHeightPixels = *pixels;
                     r.lineHeightRatio.reset();
                     return true;
                 }
                 const auto ratio = UIText::ParseFiniteFloat(trimmed);
                 if (!ratio || *ratio <= 0.0f) {
                     return false;
                 }
                 r.lineHeightRatio = *ratio;
                 r.lineHeightPixels.reset();
                 return true;
             }},
        };

        // Properties that are accepted and mean nothing to a UI that is not a browser, so they are not a defect
        bool IsIgnorable(StringView property, StringView value) {
            if (property == "position") {
                return IsOneOf(AsciiText::ToLowerString(value), {"absolute", "relative", "static", "fixed"});
            }
            return IsOneOf(property, {"box-sizing", "cursor", "user-select", "-webkit-user-select", "-webkit-tap-highlight-color"});
        }

    }  // namespace

    ApplyResult ApplyDeclaration(Resolved& resolved, const UICssDeclaration& declaration) {
        for (const PropertyHandler& entry : kPropertyHandlers) {
            if (entry.name == declaration.property) {
                return entry.handler(resolved, declaration.value) ? ApplyResult::Applied : ApplyResult::BadValue;
            }
        }
        if (IsIgnorable(declaration.property, declaration.value)) {
            return ApplyResult::Ignored;
        }
        return declaration.property == "position" ? ApplyResult::BadValue : ApplyResult::UnknownProperty;
    }

    Resolved Resolve(const DeclarationList& list) {
        Resolved resolved;
        for (const UICssDeclaration* declaration : list) {
            ApplyDeclaration(resolved, *declaration);
        }
        return resolved;
    }

}  // namespace BECore::UIWebDetail
