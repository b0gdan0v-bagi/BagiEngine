#include "UIWebCompiler.h"

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UIHtmlParser.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISwitchComponent.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UITextPainter.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVariantCondition.h>
#include <BECore/UI/UIWebStates.h>
#include <BECore/UI/UIWebText.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/hash_set.h>

namespace BECore {

    namespace {

        constexpr StringView kHtmlSource = "html";
        constexpr StringView kCssSource = "css";
        constexpr StringView kWidgetAttribute = "data-widget";
        constexpr char kLineBreakMarker = '\x01';  // a `<br>` while the text of a label is gathered; the white space of the source is never this
        constexpr size_t kBoxValueMax = 4;
        constexpr int kFontWeightNormal = 400;
        constexpr int kFontWeightBold = 700;
        constexpr float kFontWeightMin = 100.0f;
        constexpr float kFontWeightMax = 900.0f;
        constexpr float kFontWeightStep = 100.0f;
        constexpr size_t kTextShadowMinNumbers = 2;  // offsetX, offsetY
        constexpr size_t kTextShadowMaxNumbers = 3;  // ... and the blur
        constexpr size_t kTextShadowBlurIndex = 2;
        constexpr float kMillisecondsToSeconds = 0.001f;
        constexpr float kPercentToFraction = 0.01f;

        // The composed button (`ui-controls.md`, "Components"): the attributes that live on its components and the name suffixes of the children of an icon button. A plain text element
        // carries the same text component, a picture the image one
        constexpr StringView kTextComponentKeys[] = {"text",     "font", "fontFamily",  "fontWeight",  "textColor",   "align",     "verticalAlign",
                                                     "overflow", "wrap", "lineSpacing", "minFontSize", "textOutline", "textShadow"};
        constexpr StringView kClickerKeys[] = {"action", "value", "disabled"};
        // The fields of the `UITransitionComponent` a `transition` makes (written as attributes of the node, moved into the component by the writers)
        constexpr StringView kTransitionKeys[] = {"fade", "scaleFrom", "slideX", "slideY", "duration", "ease", "inputDuringTransition"};
        constexpr StringView kImageKeys[] = {"sprite", "stretch"};  // of the `UIImageComponent` of an `img`
        // What `data-badge` and `data-counter` become. Among the attributes of a node the keys have names of their own (`bind` and `color` are the element's), and the writers move
        // them into the component; the first key of each is what makes the component
        struct ComponentKey {
            StringView attribute;
            StringView field;
        };
        constexpr ComponentKey kBadgeKeys[] = {{"badgeBind", "bind"}, {"badgeKind", "kind"}, {"badgeColor", "color"}};
        constexpr ComponentKey kCounterKeys[] = {{"counterBind", "bind"}, {"counterDuration", "duration"}};
        constexpr ComponentKey kWindowButtonKeys[] = {{"windowOpen", "open"}, {"windowClose", "close"}};  // `data-open` and `data-close`; either one makes the component
        constexpr const char* kWindowButtonAttributes[] = {"data-open", "data-close"};
        constexpr ComponentKey kStatesKeys[] = {{"statesBind", "bind"}};  // of `data-state`, the states a variable turns on
        // What a header cell and the row template of a table become. The column component is made by its marker, with no field of its own too; the clicker of a row by its action
        constexpr StringView kColumnKey = "column";
        constexpr ComponentKey kColumnFields[] = {{"columnSortKey", "sortKey"}, {"columnResizable", "resizable"}};
        constexpr ComponentKey kRowClickerKeys[] = {{"rowAction", "action"}, {"rowValue", "value"}, {"rowDisabled", "disabled"}};
        constexpr StringView kColumnSizeKeys[] = {"width", "flex", "minWidth", "maxWidth"};  // of the header cell, and of no cell of a row
        constexpr StringView kIconKeys[] = {"icon", "iconTint", "tint"};                     // `tint` is the one the icon child ends with, which only a variant writes by that name
        constexpr StringView kStackKeys[] = {"layout", "direction", "spacing", "padding", "crossAlign", "wrapChildren"};
        // What a button or a toggle does with its text and a `UITextComponent` does not
        struct ButtonTextDefault {
            StringView key;
            StringView value;
        };
        constexpr ButtonTextDefault kButtonTextDefaults[] = {{"align", "Center"}, {"verticalAlign", "Center"}, {"wrap", "false"}};
        constexpr StringView kIconSuffix = "Icon";
        constexpr StringView kCaptionSuffix = "Caption";

        // The composed toggle and slider (`ui-controls.md`, "Components"): the attributes of their components and the row of a toggle, which step 3 of the content migration (`BECore/Migrate/Steps/`)
        // writes the same
        constexpr StringView kToggleKeys[] = {"bind", "action", "onValue", "offValue"};
        constexpr StringView kSwitchKeys[] = {"trackColor", "fillColor", "thumbColor", "partShape"};  // the switch of a toggle and the slider have them under the same names
        constexpr StringView kSliderKeys[] = {"bind", "action", "minValue", "maxValue", "step"};
        constexpr ButtonTextDefault kToggleTextDefaults[] = {{"verticalAlign", "Center"}, {"wrap", "false"}};  // what the caption of a toggle does with its text
        constexpr StringView kSwitchSuffix = "Switch";
        constexpr const char* kFadeWhenDisabledKey = "fadeWhenDisabled";  ///< the caption of a toggle fades while it is disabled

        // The component of an `<input>` and the values of its `data-filter`
        constexpr StringView kFieldKeys[] = {"bind",       "action",     "placeholder", "maxLength",        "filter",         "allowed",    "font",
                                             "fontFamily", "fontWeight", "textColor",   "placeholderColor", "selectionColor", "caretColor", "focusColor"};
        struct FilterName {
            StringView name;
            UITextFilter filter;
        };
        constexpr FilterName kFilterNames[] = {{"digits", UITextFilter::Digits}, {"latin", UITextFilter::Latin}, {"latin-digits", UITextFilter::LatinDigits}};

        // The fields of the `UIChartComponent` of a chart, in the order they are written, and the `data-*` attributes of the element that give them
        constexpr StringView kChartKeys[] = {"xMin",   "xMax",      "yMin",    "yMax", "grid",    "axisColor", "gridColor", "xTitle",   "yTitle",
                                             "legend", "textColor", "readout", "zoom", "heatmap", "lowColor",  "highColor", "valueMin", "valueMax"};
        struct ChartAttribute {
            const char* attribute;
            const char* field;
        };
        constexpr ChartAttribute kChartNumbers[] = {{"data-x-min", "xMin"}, {"data-x-max", "xMax"},         {"data-y-min", "yMin"},
                                                    {"data-y-max", "yMax"}, {"data-value-min", "valueMin"}, {"data-value-max", "valueMax"}};
        constexpr ChartAttribute kChartSwitches[] = {{"data-grid", "grid"}, {"data-legend", "legend"}, {"data-readout", "readout"}};
        constexpr ChartAttribute kChartTexts[] = {{"data-x-title", "xTitle"}, {"data-y-title", "yTitle"}, {"data-heatmap", "heatmap"}};
        constexpr const char* kChartZoomAttribute = "data-zoom";
        // The children of a chart are its series: what they are made from, and the key among the attributes of the chart's node under which the colour of each is (so a variant
        // or a state that changes it is reported as any other change)
        constexpr const char* kSeriesAttribute = "data-series";
        constexpr const char* kSeriesOnlyAttributes[] = {kSeriesAttribute, "data-label", "data-mode", "data-width"};
        constexpr StringView kSeriesColorKey = "series background ";
        struct ZoomName {
            StringView name;
            UIChartZoom zoom;
        };
        constexpr ZoomName kZoomNames[] = {{"none", UIChartZoom::None}, {"x", UIChartZoom::X}, {"y", UIChartZoom::Y}, {"both", UIChartZoom::Both}};
        struct ModeName {
            StringView name;
            UIChartMode mode;
        };
        constexpr ModeName kModeNames[] = {{"line", UIChartMode::Line}, {"points", UIChartMode::Points}, {"both", UIChartMode::Both}};

        // Every `data-*` name the compile reads, so another one is a typo or a wish
        constexpr StringView kDataAttributes[] = {
            "data-action", "data-allowed", "data-badge",       "data-badge-kind",    "data-bind",    "data-close",   "data-counter",       "data-counter-time", "data-dim-time",  "data-filter",
            "data-grid",   "data-heatmap", "data-icon",        "data-icon-position", "data-indent",  "data-label",   "data-legend",        "data-max",          "data-min",       "data-mode",
            "data-multi",  "data-off",     "data-on",          "data-open",          "data-preview", "data-readout", "data-rename-action", "data-resizable",    "data-select",    "data-select-action",
            "data-series", "data-sort",    "data-sort-action", "data-sort-key",      "data-state",   "data-step",    "data-value",         "data-value-max",    "data-value-min", "data-widget",
            "data-width",  "data-x-max",   "data-x-min",       "data-x-title",       "data-y-max",   "data-y-min",   "data-y-title",       "data-zoom"};
        constexpr StringView kDataPrefix = "data-";
        // What makes a component or a state of an element, so it is lost on what makes no element
        constexpr const char* kElementOnlyAttributes[] = {"data-badge", "data-counter", "data-state", "data-open", "data-close"};
        // Properties whose zero or `none` is what an inline element has anyway
        constexpr StringView kResettableProperties[] = {"margin", "padding", "border", "border-width", "background"};

        template <size_t N>
        bool IsKeyOf(const StringView (&keys)[N], StringView key) {
            return std::find(std::begin(keys), std::end(keys), key) != std::end(keys);
        }

        /// A key that goes into a component of its own, so no writer puts it on the element
        bool IsComponentKey(StringView key) {
            const auto matches = [key](const ComponentKey& entry) { return entry.attribute == key; };
            if (key == kColumnKey || std::any_of(std::begin(kColumnFields), std::end(kColumnFields), matches) || std::any_of(std::begin(kRowClickerKeys), std::end(kRowClickerKeys), matches)) {
                return true;
            }
            return IsKeyOf(kTransitionKeys, key) || std::any_of(std::begin(kBadgeKeys), std::end(kBadgeKeys), matches) || std::any_of(std::begin(kCounterKeys), std::end(kCounterKeys), matches) ||
                   std::any_of(std::begin(kWindowButtonKeys), std::end(kWindowButtonKeys), matches) || std::any_of(std::begin(kStatesKeys), std::end(kStatesKeys), matches);
        }

        // The kinds of element the compile writes
        CORE_ENUM(WebKind, uint8_t, Group, Panel, Scroll, Label, Button, Image, Segmented, Pages, List, Table, Tree, Windows, Toggle, Slider, Progress, Input, Chart)

        // The part of a `data-widget="table"` an element is, by its place: the two children of the table and their children
        CORE_ENUM(TableRole, uint8_t, None, Header, Row, HeaderCell, RowCell)

        const char* TypeName(WebKind kind) {
            switch (kind) {
                case WebKind::Panel:
                    return "UIPanel";
                case WebKind::Scroll:
                    return "UIScrollView";
                case WebKind::Segmented:
                    return "UISegmented";
                case WebKind::Pages:
                    return "UIPages";
                case WebKind::List:
                    return "UIListView";
                case WebKind::Table:
                    return "UITable";
                case WebKind::Tree:
                    return "UITreeView";
                case WebKind::Windows:
                    return "UIWindowLayer";
                case WebKind::Progress:
                    return "UIProgressBar";
                case WebKind::Group:
                case WebKind::Label:   // a `UIElement` with a `UITextComponent`
                case WebKind::Image:   // a `UIElement` with a `UIImageComponent`
                case WebKind::Button:  // written by `WriteButton`, a composed `UIElement`
                case WebKind::Toggle:  // by `WriteToggle`
                case WebKind::Slider:  // by `WriteSlider`
                case WebKind::Input:   // by `WriteInput`
                case WebKind::Chart:   // by `WriteChart`
                    break;
            }
            return "UIElement";
        }

        /// A kind whose caption is its text (a toggle's is the text of its caption child)
        bool IsTextKind(WebKind kind) {
            return kind == WebKind::Label || kind == WebKind::Button || kind == WebKind::Toggle;
        }

        // The kinds a `data-widget` names: the value of the attribute (lower case) and what it becomes
        struct WidgetName {
            StringView name;
            WebKind kind;
        };
        constexpr WidgetName kWidgetNames[] = {{"segmented", WebKind::Segmented}, {"toggle", WebKind::Toggle}, {"slider", WebKind::Slider},   {"progress", WebKind::Progress},
                                               {"pages", WebKind::Pages},         {"list", WebKind::List},     {"windows", WebKind::Windows}, {"table", WebKind::Table},
                                               {"tree", WebKind::Tree},           {"chart", WebKind::Chart}};

        bool IsWidgetKind(WebKind kind) {
            return std::any_of(std::begin(kWidgetNames), std::end(kWidgetNames), [kind](const WidgetName& widget) { return widget.kind == kind; });
        }

        /// A kind that is a control of its own whose children (if the markup has any) are not read as elements: its content is its text or nothing
        bool ReadsChildren(WebKind kind) {
            return kind == WebKind::Group || kind == WebKind::Panel || kind == WebKind::Scroll || kind == WebKind::Segmented || kind == WebKind::Pages || kind == WebKind::List ||
                   kind == WebKind::Table || kind == WebKind::Tree || kind == WebKind::Windows;
        }

        bool IsOneOf(StringView tag, std::initializer_list<StringView> names) {
            return std::find(names.begin(), names.end(), tag) != names.end();
        }

        bool IsIgnoredTag(StringView tag) {
            return IsOneOf(tag, {"head", "style", "link", "script", "meta", "title", "noscript", "template", "br"});
        }

        bool IsTransparentTag(StringView tag) {
            return IsOneOf(tag, {"html", "body"});
        }

        bool IsContainerTag(StringView tag) {
            return IsOneOf(tag, {"div", "section", "article", "nav", "header", "footer", "main", "aside", "ul", "ol", "li", "form", "fieldset", "figure"});
        }

        bool IsLabelTag(StringView tag) {
            return IsOneOf(tag, {"span", "p", "h1", "h2", "h3", "h4", "h5", "h6", "label", "strong", "b", "i", "em", "small", "a", "code"});
        }

        /// Whether a declaration only says what an inline element has without it
        bool IsReset(StringView property, StringView value) {
            const String lower = AsciiText::ToLowerString(value);
            if (property == "display") {
                return lower != "none";
            }
            if (property == "visibility") {
                return lower == "visible";
            }
            if (!IsKeyOf(kResettableProperties, property)) {
                return false;
            }
            const auto words = UIWebText::SplitWords(lower);
            return std::all_of(words.begin(), words.end(), [](StringView word) { return word == "none" || UIWebText::ParsePixels(word) == 0.0f; });
        }

        /// A tag that may sit inside the text of a label
        bool IsInlineTag(StringView tag) {
            return IsOneOf(tag, {"span", "b", "i", "u", "em", "strong", "small", "a", "code", "mark", "sub", "sup", "br", "label"});
        }

        /// The properties CSS inherits that the compile follows
        bool IsInherited(StringView property) {
            return IsOneOf(property, {"color", "font-size", "font-family", "font-weight", "text-shadow", "-be-text-outline", "text-align", "line-height", "white-space"});
        }

        // ---- the values of the properties --------------------------------------------------------------------------------

        /// `-be-text-outline` (width in pixels, colour) and `text-shadow` (offsets in pixels, colour) after parsing
        struct TextOutlineValue {
            float width = 0.0f;
            UIColor color;
        };
        struct TextShadowValue {
            float offsetX = 0.0f;
            float offsetY = 0.0f;
            UIColor color;
        };

        /// A `transition` value: the seconds of each kind of change it names (not set: not named) and the easing of the fade and the slide
        struct TransitionValue {
            Optional<float> fade;                 ///< `opacity`
            Optional<float> transform;            ///< `transform`: the scale and the slide of `-be-transition-scale` / `-be-transition-slide`
            bool transformFirst = false;          ///< `transform` is named before `opacity`: its time is the shared duration
            Optional<float> state;                ///< `background-color`, `color`, `border-color`, `all`: the look of a state
            EaseType ease = EaseType::QuadInOut;  ///< CSS's default easing is `ease`
        };

        /// A value of `overflow`: `Scroll` is `auto` as much as `scroll`
        CORE_ENUM(OverflowMode, uint8_t, Visible, Scroll, Hidden)

        /// What the declarations of one element come to, last one winning. Every field is "not set" until a declaration sets it
        struct Resolved {
            bool displayNone = false;
            bool visibilityHidden = false;
            bool flex = false;
            Optional<float> left;
            Optional<float> right;
            Optional<float> top;
            Optional<float> bottom;
            String anchor;
            Optional<UILength> width;
            Optional<UILength> height;
            Optional<UILength> minWidth;
            Optional<UILength> maxWidth;
            Optional<UILength> minHeight;
            Optional<UILength> maxHeight;
            Optional<float> aspectRatio;
            String objectFit;
            Optional<UIEdges> margin;
            Optional<UIEdges> padding;
            Optional<float> gap;
            Optional<float> flexGrow;
            String flexDirection;
            Optional<bool> wrapChildren;
            String alignItems;
            Optional<UIColor> background;
            String sprite;
            Optional<UIWebText::GradientSpec> gradient;
            Optional<UICorners> cornerRadius;
            Optional<float> borderWidth;
            Optional<UIColor> borderColor;
            bool borderHidden = false;  ///< `border-style: none`
            Optional<UIWebText::BoxShadows> shadows;
            Optional<UIColor> highlight;
            Optional<UIPartShape> partShape;
            Optional<UIEdges> slice;
            Optional<bool> pointerEvents;
            OverflowMode overflow = OverflowMode::Visible;  ///< the shorthand, which drops an earlier `overflow-x` / `overflow-y`
            Optional<OverflowMode> overflowX;
            Optional<OverflowMode> overflowY;
            Optional<UIScrollSnap> scrollSnap;
            Optional<UIScrollBarMode> scrollBar;
            Optional<UIColor> textColor;
            Optional<float> fontSize;
            String fontPath;
            String fontFamily;  ///< a name of the `families` table of TextConfig.xml, which the compiler does not know: a name nobody registered is the label's warning at run time
            Optional<int> fontWeight;
            Optional<TextOutlineValue> textOutline;
            Optional<TextShadowValue> textShadow;
            String textAlign;
            String verticalAlign;
            String textOverflow;
            Optional<bool> textFit;
            Optional<float> minFontSize;
            Optional<bool> wrapText;
            Optional<float> lineHeightRatio;
            Optional<float> lineHeightPixels;
            Optional<UIColor> trackColor;
            Optional<UIColor> fillColor;
            Optional<UIColor> thumbColor;
            Optional<UIColor> iconColor;
            Optional<UIColor> badgeColor;
            Optional<UIColor> dimColor;
            Optional<UIColor> caretColor;
            Optional<UIColor> placeholderColor;
            Optional<UIColor> selectionColor;
            Optional<UIColor> focusColor;
            Optional<UIColor> axisColor;
            Optional<UIColor> gridColor;
            Optional<UIColor> lowColor;
            Optional<UIColor> highColor;
            Optional<float> opacity;
            Optional<TransitionValue> transition;
            Optional<float> transitionScale;
            Optional<Pair<float, float>> transitionSlide;
            Optional<bool> transitionInput;
            /// Set by a handler that applied a value with a caveat (a blurred shadow drawn hard): the check of the declarations reports it, the value still counts
            String note;
        };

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

        CORE_ENUM(ApplyResult, uint8_t, Applied, Ignored, BadValue, UnknownProperty)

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

        // ---- the attributes of an element --------------------------------------------------------------------------------

        /// The attributes of one `<element>` in the order they are written; setting a key again replaces its value in place
        class Attrs {
        public:
            void Set(StringView key, String value) {
                for (auto& entry : _entries) {
                    if (entry.first == key) {
                        entry.second = std::move(value);
                        return;
                    }
                }
                _entries.emplace_back(String(key), std::move(value));
            }

            [[nodiscard]] const String* Find(StringView key) const {
                for (const auto& entry : _entries) {
                    if (entry.first == key) {
                        return &entry.second;
                    }
                }
                return nullptr;
            }

            void Remove(StringView key) {
                eastl::erase_if(_entries, [key](const Pair<String, String>& entry) { return entry.first == key; });
            }

            [[nodiscard]] const Vector<Pair<String, String>>& Entries() const {
                return _entries;
            }

        private:
            Vector<Pair<String, String>> _entries;
        };

        String Number(float value) {
            return Format("{}", value + 0.0f);  // + 0 turns -0 into 0
        }

        // A share of the parent as a percent length. Rounded to a hundredth of a percent: the float product of a share and 100 is not exact (0.6 would be written 60.000004%)
        String Percent(float share) {
            return Format("{}%", std::round(share * 10000.0f) / 100.0f);
        }

        // What a variant can change, and the value an absent attribute stands for
        struct OverridableKey {
            StringView name;
            StringView defaultValue;
        };
        constexpr StringView kNoColor = "0,0,0,0";
        constexpr StringView kWhiteText = "255,255,255,255";  // the default `textColor` and `tint`
        constexpr StringView kNoShadow = "0,0,0,0,#00000000";
        constexpr OverridableKey kOverridableKeys[] = {{"visible", "true"},
                                                       {"anchor", "TopLeft"},
                                                       {"x", "0"},
                                                       {"y", "0"},
                                                       {"width", "0"},
                                                       {"height", "0"},
                                                       {"direction", "Vertical"},
                                                       {"fontSize", "0"},
                                                       {"color", kNoColor},
                                                       {"hoverColor", kNoColor},
                                                       {"pressedColor", kNoColor},
                                                       {"disabledColor", kNoColor},
                                                       {"selectedColor", kNoColor},
                                                       {"gradientColor", kNoColor},
                                                       {"borderColor", kNoColor},
                                                       {"borderWidth", "0"},
                                                       {"highlight", kNoColor},
                                                       {"shadow", kNoShadow},
                                                       {"glow", kNoShadow},
                                                       {"opacity", "1"},
                                                       {"textColor", kWhiteText},
                                                       {"tint", kWhiteText}};
        constexpr StringView kPseudoColorKeys[] = {"hoverColor", "pressedColor", "disabledColor", "selectedColor"};  // what the `:hover`... rules become
        constexpr StringView kBackgroundPrefix = "background";                                                       // the properties that give a fill
        constexpr StringView kEdgeKeys[] = {"anchorMin", "anchorMax", "pivot"};                                      // the placement no variant writes
        constexpr StringView kPlacementKeys[] = {"anchor", "x", "y"};                                                // what only means something with the edges it was made for
        constexpr StringView kVariantCan = "a variant can change only visibility, anchor, offset, size, direction, font size, colors, the border, shadows and opacity";

        const OverridableKey* FindOverridable(StringView key) {
            for (const OverridableKey& candidate : kOverridableKeys) {
                if (candidate.name == key) {
                    return &candidate;
                }
            }
            return nullptr;
        }

        // ---- the tree the compile writes ---------------------------------------------------------------------------------

        struct WebNode {
            int html = UIHtmlNode::kNoNode;
            WebKind kind = WebKind::Group;
            TableRole role = TableRole::None;
            String name;
            int parent = -1;
            Vector<int> children;
            String text;
            Vector<int> series;  ///< of a chart: the HTML nodes of its series
        };

        CORE_ENUM(CascadeState, uint8_t, None, Hover, Active, Disabled, Checked)

        UICssPseudo ToPseudo(CascadeState state) {
            switch (state) {
                case CascadeState::Hover:
                    return UICssPseudo::Hover;
                case CascadeState::Active:
                    return UICssPseudo::Active;
                case CascadeState::Disabled:
                    return UICssPseudo::Disabled;
                case CascadeState::Checked:
                    return UICssPseudo::Checked;
                case CascadeState::None:
                    break;
            }
            return UICssPseudo::None;
        }

        /// The declarations in effect for an element, the one that wins last
        using DeclarationList = Vector<const UICssDeclaration*>;

        class Compiler {
        public:
            Compiler(StringView html, const UIWebCompiler::StylesheetLoader& loader, UIWebReport& report) : _loader(loader), _report(report) {
                _document = UIHtmlParser::Parse(html, report);
            }

            String Run() {
                CollectStyles();
                CheckDeclarations();
                _states = UIWebStates::Read(_document, _sheet, _report);

                _baseStyles = Cascade(-1, CascadeState::None);
                const Vector<DeclarationList>& base = _baseStyles;
                BuildTree(UIHtmlDocument::kRootIndex, -1, base);
                _baseAttrs.reserve(_nodes.size());
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    _baseAttrs.push_back(BuildAttrs(static_cast<int>(i), base, &_report));
                    ReportUnshown(static_cast<int>(i), base);
                }
                ApplyStates(-1, nullptr, _baseAttrs);

                const Vector<VariantOutput> variants = BuildVariants(base);
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (_nodes[i].kind != WebKind::Scroll && _nodes[i].kind != WebKind::List) {
                        _baseAttrs[i].Remove("scrollAxis");
                    }
                }
                return Write(variants);
            }

        private:
            struct Override {
                int node = -1;
                Vector<Pair<String, String>> values;
            };

            struct VariantOutput {
                int media = -1;                         ///< index into the media blocks of the sheet, -1 none
                const UIWebStateSet* states = nullptr;  ///< null: none
                Vector<Override> overrides;
            };

            /// What one variant is compared under
            struct VariantInput {
                int media = -1;
                const UIWebStateSet* states = nullptr;
                const Vector<DeclarationList>& baseStyles;
                const Vector<DeclarationList>& styles;
            };

            // ---- reading the style sheets ----

            void CollectStyles() {
                _inlineStyles.resize(_document.nodes.size());
                for (size_t i = 0; i < _document.nodes.size(); ++i) {
                    const UIHtmlNode& node = _document.nodes[i];
                    if (!node.IsElement()) {
                        continue;
                    }
                    if (node.tag == "style") {
                        for (const int child : node.children) {
                            UICssParser::ParseInto(_sheet, _document.nodes[child].text, kCssSource, _document.nodes[child].line, _report);
                        }
                    } else if (node.tag == "link") {
                        ReadLink(node);
                    }
                    if (const String* style = node.FindAttribute("style")) {
                        _inlineStyles[i] = UICssParser::ParseDeclarations(*style, node.line, UICssDeclaration::kHtmlSource, _report);
                    }
                }
            }

            void ReadLink(const UIHtmlNode& link) {
                const String* rel = link.FindAttribute("rel");
                const String* href = link.FindAttribute("href");
                const bool stylesheet = rel != nullptr && AsciiText::ToLowerString(*rel) == "stylesheet";
                if (stylesheet != (href != nullptr)) {
                    _report.AddOnce(kHtmlSource, link.line, "a <link> loads a style sheet only with rel=\"stylesheet\" and an href: this one is left out");
                }
                if (!stylesheet || href == nullptr) {
                    return;
                }
                Optional<String> css = _loader ? _loader(*href) : std::nullopt;
                if (!css) {
                    _report.AddOnce(kHtmlSource, link.line, Format("the style sheet '{}' cannot be read", href->c_str()));
                    return;
                }
                UICssParser::ParseInto(_sheet, *css, Format("css:{}", href->c_str()), 1, _report);
            }

            [[nodiscard]] StringView SourceOf(const UICssDeclaration& declaration) const {
                return declaration.sourceId == UICssDeclaration::kHtmlSource ? kHtmlSource : StringView(_sheet.sources[declaration.sourceId]);
            }

            /// Every declaration is looked at once, whether or not an element matches it, so a typo does not stay silent
            void CheckDeclarations() {
                for (const UICssRule& rule : _sheet.rules) {
                    for (const UICssDeclaration& declaration : rule.declarations) {
                        CheckDeclaration(declaration);
                    }
                }
                for (const auto& declarations : _inlineStyles) {
                    for (const UICssDeclaration& declaration : declarations) {
                        ++_report.declarations;
                        CheckDeclaration(declaration);
                    }
                }
            }

            void CheckDeclaration(const UICssDeclaration& declaration) {
                Resolved scratch;
                const ApplyResult result = ApplyDeclaration(scratch, declaration);
                if (result == ApplyResult::Applied && !scratch.note.empty()) {
                    // Understood, with a caveat: the value counts and the declaration is still reported once
                    if (_report.AddOnce(SourceOf(declaration), declaration.line,
                                        Format("'{}: {}': {}", UIText::Excerpt(declaration.property).c_str(), UIText::Excerpt(declaration.value).c_str(), scratch.note.c_str()))) {
                        ++_report.declarationsUnsupported;
                    }
                }
                if (result == ApplyResult::Applied && declaration.property == "box-shadow") {
                    const auto shadows = UIWebText::ParseBoxShadows(declaration.value);
                    if (shadows && shadows->count > UIWebText::kMaxShadowLayers &&
                        _report.AddOnce(SourceOf(declaration), declaration.line,
                                        Format("box-shadow holds at most {} layers (the shadow and the glow of a box): the rest is left out", UIWebText::kMaxShadowLayers))) {
                        ++_report.declarationsUnsupported;
                    }
                }
                if (result == ApplyResult::Applied || result == ApplyResult::Ignored) {
                    return;
                }
                const bool hasVar = AsciiText::ToLowerString(declaration.value).find("var(") != String::npos;
                const String message = result == ApplyResult::UnknownProperty ? Format("property '{}' is not supported", UIText::Excerpt(declaration.property).c_str())
                                       : hasVar                               ? Format("'{}: {}': var() is read only as var(--name) of a theme token, with no fallback value, where a color is read",
                                                                                       UIText::Excerpt(declaration.property).c_str(), UIText::Excerpt(declaration.value).c_str())
                                                : Format("'{}: {}' is not understood or not supported", UIText::Excerpt(declaration.property).c_str(), UIText::Excerpt(declaration.value).c_str());
                if (_report.AddOnce(SourceOf(declaration), declaration.line, message)) {
                    ++_report.declarationsUnsupported;
                }
            }

            // ---- the cascade ----

            /// One step, and for a compound with classes the scan of the element's `class` attribute once per class (the scan is as long as the attribute and a miss reads all of it).
            /// False without looking once the work is spent
            [[nodiscard]] bool MatchesCompound(int node, const UICssCompound& compound) {
                const UIHtmlNode& element = _document.nodes[node];
                size_t cost = 1;
                if (!compound.classes.empty()) {
                    const String* classAttribute = element.FindAttribute("class");
                    const size_t scanBytes = classAttribute != nullptr ? classAttribute->size() : 0;
                    cost += compound.classes.size() * (1 + scanBytes / UIWebCompiler::kClassScanUnit);
                }
                if (!SpendCascadeWork(cost)) {
                    return false;
                }
                if (!compound.tag.empty() && element.tag != compound.tag) {
                    return false;
                }
                if (!compound.id.empty()) {
                    const String* id = element.FindAttribute("id");
                    if (id == nullptr || *id != compound.id) {
                        return false;
                    }
                }
                return std::all_of(compound.classes.begin(), compound.classes.end(), [&](const String& className) { return element.HasClass(className) || IsOnClass(node, className); });
            }

            /// Whether @p className is a state the cascade running now has on, which counts as a class of the elements that declare it
            [[nodiscard]] bool IsOnClass(int node, const String& className) const {
                const bool on = _everyStateOn || (_onStates != nullptr && eastl::find(_onStates->begin(), _onStates->end(), className) != _onStates->end());
                return on && _states.IsDeclared(node, className);
            }

            /// Which (part of the selector, level above the element) pairs were tried and did not match. A selector is `a b c` and an ancestor chain is a path, so the same pair is
            /// asked again by every way down to it: without this memory `a a a a a a a b` over a chain of `a` costs the number of ways to choose its parts
            struct SelectorMemory {
                uint64_t failed[UICssParser::kMaxSelectorParts] = {};
            };
            static_assert(UIHtmlParser::kMaxDepth <= 64, "a level above the element is a bit of a 64-bit mask");

            [[nodiscard]] bool MatchesSelector(int node, const UICssSelector& selector) {
                SelectorMemory memory;
                return MatchesPart(node, 0, selector, selector.compounds.size() - 1, memory);
            }

            /// Whether @p node, @p level steps above the element, matches part @p index of @p selector and the parts to the left of it match above it
            [[nodiscard]] bool MatchesPart(int node, size_t level, const UICssSelector& selector, size_t index, SelectorMemory& memory) {
                if (!MatchesCompound(node, selector.compounds[index])) {
                    return false;
                }
                if (index == 0) {
                    return true;
                }
                const int parent = _document.nodes[node].parent;
                const auto matchesAbove = [&](int ancestor, size_t ancestorLevel) {
                    const uint64_t bit = uint64_t{1} << ancestorLevel;
                    if ((memory.failed[index - 1] & bit) != 0) {
                        return false;
                    }
                    if (MatchesPart(ancestor, ancestorLevel, selector, index - 1, memory)) {
                        return true;
                    }
                    memory.failed[index - 1] |= bit;
                    return false;
                };
                if (selector.compounds[index].combinator == UICssCombinator::Child) {
                    return parent != UIHtmlDocument::kRootIndex && matchesAbove(parent, level + 1);
                }
                size_t ancestorLevel = level + 1;
                for (int ancestor = parent; ancestor != UIHtmlDocument::kRootIndex && !CascadeSpent(); ancestor = _document.nodes[ancestor].parent, ++ancestorLevel) {
                    if (matchesAbove(ancestor, ancestorLevel)) {
                        return true;
                    }
                }
                return false;
            }

            [[nodiscard]] bool CascadeSpent() const {
                return _cascadeWork > UIWebCompiler::kMaxCascadeWork;
            }

            /// Takes @p steps from the work the cascades of this compile may do (UIWebCompiler::kMaxCascadeWork). False, with one entry in the report, once it is spent; after that
            /// it takes nothing and says nothing, so the matcher that is still unwinding costs no more
            [[nodiscard]] bool SpendCascadeWork(size_t steps) {
                if (CascadeSpent()) {
                    return false;
                }
                _cascadeWork += steps;
                if (_cascadeWork <= UIWebCompiler::kMaxCascadeWork) {
                    return true;
                }
                _report.AddOnce(kCssSource, 0,
                                Format("the style sheets are too large for this document (more than {} steps of matching): the rest of the styling is left out", UIWebCompiler::kMaxCascadeWork));
                return false;
            }

            struct Match {
                const UICssDeclaration* declaration = nullptr;
                bool important = false;
                bool inlineStyle = false;
                uint32_t specificity = 0;
                uint32_t order = 0;
                uint32_t index = 0;

                [[nodiscard]] bool operator<(const Match& other) const {
                    return std::tie(important, inlineStyle, specificity, order, index) < std::tie(other.important, other.inlineStyle, other.specificity, other.order, other.index);
                }
            };

            /// The declarations in effect for every HTML node when the rules of @p media apply (-1: only those outside `@media`), every button is in @p state and the states of @p on
            /// are on for the elements that declare them
            [[nodiscard]] Vector<DeclarationList> Cascade(int media, CascadeState state, const UIWebStateSet* on = nullptr) {
                _onStates = on != nullptr ? &on->names : nullptr;
                Vector<DeclarationList> styles(_document.nodes.size());
                // What each element hands to its children: kept short, or every child would copy all the declarations of all its ancestors
                Vector<DeclarationList> handedDown(_document.nodes.size());
                for (size_t i = 1; i < _document.nodes.size(); ++i) {
                    const UIHtmlNode& node = _document.nodes[i];
                    if (!node.IsElement()) {
                        continue;
                    }
                    DeclarationList& list = styles[i];
                    if (node.parent != UIHtmlDocument::kRootIndex) {
                        for (const UICssDeclaration* inherited : handedDown[node.parent]) {
                            // A button keeps its own text alignment and wrapping, like a browser's default style sheet, so these two do not reach it
                            const bool buttonKeeps = node.tag == "button" && (inherited->property == "text-align" || inherited->property == "white-space");
                            if (!buttonKeeps) {
                                list.push_back(inherited);
                            }
                        }
                    }

                    Vector<Match> matches;
                    const size_t ruleCount = SpendCascadeWork(_sheet.rules.size() + list.size()) ? _sheet.rules.size() : 0;
                    for (size_t r = 0; r < ruleCount && !CascadeSpent(); ++r) {
                        const UICssRule& rule = _sheet.rules[r];
                        if (rule.media != -1 && rule.media != media) {
                            continue;
                        }
                        Optional<uint32_t> specificity;
                        for (const UICssSelector& selector : rule.selectors) {
                            if (!SpendCascadeWork(1)) {
                                break;
                            }
                            const UICssPseudo pseudo = selector.compounds.back().pseudo;
                            if (pseudo != UICssPseudo::None && pseudo != ToPseudo(state)) {
                                continue;
                            }
                            if (MatchesSelector(static_cast<int>(i), selector)) {
                                specificity = std::max(specificity.value_or(0), selector.specificity);
                            }
                        }
                        if (!specificity) {
                            continue;
                        }
                        for (size_t d = 0; d < rule.declarations.size(); ++d) {
                            const UICssDeclaration& declaration = rule.declarations[d];
                            matches.push_back({&declaration, declaration.important, false, *specificity, rule.order, static_cast<uint32_t>(d)});
                        }
                    }
                    if (!SpendCascadeWork(matches.size())) {
                        matches.clear();
                    }
                    for (size_t d = 0; d < _inlineStyles[i].size(); ++d) {
                        const UICssDeclaration& declaration = _inlineStyles[i][d];
                        matches.push_back({&declaration, declaration.important, true, 0, 0, static_cast<uint32_t>(d)});
                    }
                    std::sort(matches.begin(), matches.end());
                    for (const Match& match : matches) {
                        list.push_back(match.declaration);
                    }
                    if (!node.children.empty()) {
                        handedDown[i] = LastInherited(list);
                    }
                }
                return styles;
            }

            [[nodiscard]] static Resolved Resolve(const DeclarationList& list) {
                Resolved resolved;
                for (const UICssDeclaration* declaration : list) {
                    ApplyDeclaration(resolved, *declaration);
                }
                return resolved;
            }

            // ---- what an element cannot show ----

            /// What @p styles say of node @p index that nothing draws or reads; called for every set of styles the node is built from
            void ReportUnshown(int index, const Vector<DeclarationList>& styles) {
                const WebNode& node = _nodes[index];
                const Resolved r = Resolve(styles[node.html]);
                if (node.kind != WebKind::Panel) {
                    if (!r.sprite.empty()) {
                        ReportUndrawn("background-image", node);
                    }
                    if (r.slice) {
                        ReportUndrawn("border-image-slice", node);
                    }
                }
                if (!IsTextKind(node.kind) && node.kind != WebKind::Input && (!r.verticalAlign.empty() || !r.textOverflow.empty() || r.textFit.value_or(false) || r.minFontSize)) {
                    Note(&_report, Format("vertical-align, text-overflow, -be-text-fit and -be-min-font-size apply to an element with text: a <{}> has none", _document.nodes[node.html].tag.c_str()));
                }
                if (_document.nodes[node.html].HasAttribute("hidden")) {
                    ReportShownWhileHidden(_baseStyles[node.html], styles[node.html]);
                }
            }

            void ReportUndrawn(const char* property, const WebNode& node) {
                const char* tag = _document.nodes[node.html].tag.c_str();
                String drawer;
                const char* advice = "put it on a <div> around it";
                if (node.kind == WebKind::Scroll || node.kind == WebKind::List || node.kind == WebKind::Tree) {
                    drawer = "a scroll view";
                } else if (IsWidgetKind(node.kind)) {
                    const auto* widget = std::find_if(std::begin(kWidgetNames), std::end(kWidgetNames), [&node](const WidgetName& entry) { return entry.kind == node.kind; });
                    drawer = Format("data-widget=\"{}\"", String(widget->name).c_str());
                    if (node.kind == WebKind::Windows) {
                        advice = "put it on a window";
                    }
                } else if (node.kind == WebKind::Label) {
                    drawer = Format("a <{}> with text", tag);
                } else {
                    drawer = Format("a <{}>", tag);
                }
                Note(&_report, Format("{} is not drawn by {}: {}", property, drawer.c_str(), advice));
            }

            /// `hidden` wins over the styles; only a rule that comes and goes reads as meant to show the element
            void ReportShownWhileHidden(const DeclarationList& base, const DeclarationList& list) {
                for (const UICssDeclaration* declaration : list) {
                    const String value = AsciiText::ToLowerString(declaration->value);
                    const bool shows = (declaration->property == "display" && value != "none") || (declaration->property == "visibility" && value == "visible");
                    if (shows && eastl::find(base.begin(), base.end(), declaration) == base.end()) {
                        _report.AddOnce(SourceOf(*declaration), declaration->line,
                                        Format("'{}: {}' does not show an element with the hidden attribute: hidden wins", declaration->property.c_str(), UIText::Excerpt(value).c_str()));
                    }
                }
            }

            // ---- the tree ----

            /// The text of an element and of the inline elements in it: white space collapsed, a `<br>` a line break
            void GatherText(int node, String& out) const {
                for (const int child : _document.nodes[node].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement()) {
                        out += html.text;
                    } else if (html.tag == "br") {
                        out.push_back(kLineBreakMarker);
                    } else if (!IsIgnoredTag(html.tag)) {
                        GatherText(child, out);
                    }
                }
            }

            [[nodiscard]] static String CollapseWhitespace(const String& raw) {
                String result;
                bool pendingSpace = false;
                for (const char c : raw) {
                    if (c == kLineBreakMarker) {
                        result.push_back('\n');
                        pendingSpace = false;
                    } else if (UIWebText::IsSpace(c)) {
                        pendingSpace = true;
                    } else {
                        if (pendingSpace && !result.empty() && result.back() != '\n') {
                            result.push_back(' ');
                        }
                        pendingSpace = false;
                        result.push_back(c);
                    }
                }
                while (!result.empty() && result.back() == '\n') {
                    result.pop_back();
                }
                return result;
            }

            /// An element that holds text and nothing but inline elements around it
            [[nodiscard]] bool HoldsOnlyText(int node, bool& hasText) const {
                for (const int child : _document.nodes[node].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement()) {
                        hasText |= !UIWebText::TrimSpace(html.text).empty();
                    } else if (IsInlineTag(html.tag)) {
                        if (!HoldsOnlyText(child, hasText)) {
                            return false;
                        }
                    } else if (!IsIgnoredTag(html.tag)) {
                        return false;
                    }
                }
                return true;
            }

            /// A text of its own among the children (not only inside an inline element): `<div>Hello <b>big</b></div>`, not `<div><span>a</span><span>b</span></div>`
            [[nodiscard]] bool HasDirectText(int node) const {
                return std::any_of(_document.nodes[node].children.begin(), _document.nodes[node].children.end(), [&](int child) {
                    const UIHtmlNode& html = _document.nodes[child];
                    return !html.IsElement() && !UIWebText::TrimSpace(html.text).empty();
                });
            }

            [[nodiscard]] bool IsEmptyContent(int node) const {
                return std::all_of(_document.nodes[node].children.begin(), _document.nodes[node].children.end(), [&](int child) {
                    const UIHtmlNode& html = _document.nodes[child];
                    return html.IsElement() ? IsIgnoredTag(html.tag) : UIWebText::TrimSpace(html.text).empty();
                });
            }

            void BuildTree(int htmlParent, int parent, const Vector<DeclarationList>& base) {
                for (const int child : _document.nodes[htmlParent].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement()) {
                        if (!UIWebText::TrimSpace(html.text).empty() && (parent == -1 || _nodes[parent].kind != WebKind::Label)) {
                            _report.AddOnce(kHtmlSource, html.line,
                                            parent == -1 ? "text outside any element is left out: put it in a <span>" : "text next to other elements is left out: put it in a <span>");
                        }
                        continue;
                    }
                    if (IsIgnoredTag(html.tag)) {
                        continue;
                    }
                    if (IsTransparentTag(html.tag)) {
                        ReportUnreadComponent(html);
                        ReportDataOfTransparent(html);
                        if (ScrollAxisOf(Resolve(base[child]))) {
                            _report.AddOnce(kHtmlSource, html.line, Format("overflow does not apply to <{}>, which makes no element: put it on a <div>", html.tag.c_str()));
                        }
                        BuildTree(child, parent, base);
                        continue;
                    }
                    AddNode(child, parent, base);
                }
            }

            /// The kind a `data-widget` value names (not case sensitive); nothing for a name that is not a widget
            [[nodiscard]] static Optional<WebKind> WidgetKindOf(const String& widget) {
                const String lower = AsciiText::ToLowerString(widget);
                for (const WidgetName& entry : kWidgetNames) {
                    if (lower == entry.name) {
                        return entry.kind;
                    }
                }
                return std::nullopt;
            }

            /// The widget an element is, when it says `data-widget` with a name we know and is not a button, an image or an input (those keep their own kind and the attribute is reported)
            [[nodiscard]] static Optional<WebKind> WidgetOf(const UIHtmlNode& html) {
                const String* widget = html.FindAttribute(kWidgetAttribute);
                if (widget == nullptr || html.tag == "button" || html.tag == "img" || html.tag == "input") {
                    return std::nullopt;
                }
                return WidgetKindOf(*widget);
            }

            /// A number in an attribute: nothing when there is no attribute or it is not a number that is at least @p minimum
            [[nodiscard]] static Optional<float> ReadNumber(const UIHtmlNode& html, StringView attribute, float minimum = -FLT_MAX) {
                const String* text = html.FindAttribute(attribute);
                if (text == nullptr) {
                    return std::nullopt;
                }
                const auto number = UIText::ParseFiniteFloat(*text);
                return number && *number >= minimum ? number : std::nullopt;
            }

            /// A number that keeps the precision of a double (a time, a large count), as the ends of a chart's axes are
            [[nodiscard]] static Optional<double> ReadDouble(const UIHtmlNode& html, StringView attribute) {
                const String* text = html.FindAttribute(attribute);
                return text == nullptr ? std::nullopt : UIText::ParseFiniteDouble(*text);
            }

            [[nodiscard]] static Optional<UIChartZoom> ZoomOf(const String& name) {
                const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(name));
                for (const ZoomName& entry : kZoomNames) {
                    if (lower == entry.name) {
                        return entry.zoom;
                    }
                }
                return std::nullopt;
            }

            [[nodiscard]] static Optional<UIChartMode> ModeOf(const String& name) {
                const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(name));
                for (const ModeName& entry : kModeNames) {
                    if (lower == entry.name) {
                        return entry.mode;
                    }
                }
                return std::nullopt;
            }

            [[nodiscard]] static Optional<float> ReadSeriesWidth(const UIHtmlNode& html) {
                const auto width = ReadNumber(html, "data-width", 0.0f);
                return width && *width <= UIChartComponent::kMaxWidth ? width : std::nullopt;
            }

            /// The `data-*` attributes of a chart and of its series, where they stand on an element
            void CheckChartAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                for (const char* attribute : kSeriesOnlyAttributes) {
                    if (html.HasAttribute(attribute)) {
                        report(Format("{} only applies to a series of data-widget=\"chart\" (a child of it)", attribute));
                    }
                }
                if (kind != WebKind::Chart) {
                    const auto stray = [&](const char* attribute) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"chart\"", attribute));
                        }
                    };
                    for (const auto* table : {&kChartSwitches, &kChartTexts}) {
                        for (const ChartAttribute& entry : *table) {
                            stray(entry.attribute);
                        }
                    }
                    for (const ChartAttribute& entry : kChartNumbers) {
                        stray(entry.attribute);
                    }
                    stray(kChartZoomAttribute);
                    return;
                }
                if (html.HasAttribute("data-bind")) {
                    report("data-bind does not apply to data-widget=\"chart\": it shows the series its <div data-series> children name and the grid of data-heatmap");
                }
                if (html.HasAttribute("disabled")) {
                    report("disabled does not apply to data-widget=\"chart\"");
                }
                for (const ChartAttribute& entry : kChartNumbers) {
                    if (const String* text = html.FindAttribute(entry.attribute); text != nullptr && !ReadDouble(html, entry.attribute)) {
                        report(Format("{}=\"{}\" is not a number: the end follows the data", entry.attribute, text->c_str()));
                    }
                }
                for (const ChartAttribute& entry : kChartSwitches) {
                    if (const String* text = html.FindAttribute(entry.attribute); text != nullptr && *text != "true" && *text != "false") {
                        report(Format("{}=\"{}\" is not \"true\" or \"false\": the default is kept", entry.attribute, text->c_str()));
                    }
                }
                if (const String* zoom = html.FindAttribute(kChartZoomAttribute); zoom != nullptr && !ZoomOf(*zoom)) {
                    report(Format("data-zoom=\"{}\" is not supported (\"none\", \"x\", \"y\" or \"both\"): the chart does not zoom", zoom->c_str()));
                }
                if (const String* heatmap = html.FindAttribute("data-heatmap"); heatmap != nullptr && heatmap->empty()) {
                    report("data-heatmap needs the name of a grid: no heat map is drawn");
                }
            }

            /// The series of a chart are its children with `data-series`, in order; whatever else is inside it is reported and left out
            [[nodiscard]] Vector<int> GatherSeries(int htmlIndex, const Vector<DeclarationList>& base) {
                Vector<int> series;
                for (const int child : _document.nodes[htmlIndex].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                    if (!html.IsElement()) {
                        if (!UIWebText::TrimSpace(html.text).empty()) {
                            report("text inside data-widget=\"chart\" is left out: a chart holds its series only (<div data-series=\"name\">)");
                        }
                        continue;
                    }
                    if (IsIgnoredTag(html.tag)) {
                        continue;
                    }
                    const String* data = html.FindAttribute(kSeriesAttribute);
                    if (data == nullptr) {
                        report(Format("a <{}> without data-series inside data-widget=\"chart\" is left out: a chart holds its series only", html.tag.c_str()));
                    } else if (data->empty()) {
                        report("data-series needs the name of a series: the element is left out");
                    } else {
                        CheckSeries(child, Resolve(base[child]));
                        series.push_back(child);
                    }
                }
                if (series.size() > UIChartComponent::kMaxShownSeries) {
                    _report.AddOnce(kHtmlSource, _document.nodes[htmlIndex].line, Format("a chart draws {} series at most: the further ones are never shown", UIChartComponent::kMaxShownSeries));
                }
                return series;
            }

            /// What a series cannot say or show; @p style is what its declarations come to
            void CheckSeries(int htmlIndex, const Resolved& style) {
                const UIHtmlNode& html = _document.nodes[htmlIndex];
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (!IsContainerTag(html.tag) && !IsLabelTag(html.tag)) {
                    report(Format("<{}> is not supported, it is read as a <div>", html.tag.c_str()));
                }
                if (!IsEmptyContent(htmlIndex)) {
                    report("a series of data-widget=\"chart\" shows no content: what is inside it is left out (data-label names it in the legend)");
                }
                if (const String* mode = html.FindAttribute("data-mode"); mode != nullptr && !ModeOf(*mode)) {
                    report(Format("data-mode=\"{}\" is not supported (\"line\", \"points\" or \"both\"): a line is drawn", mode->c_str()));
                }
                if (const String* width = html.FindAttribute("data-width"); width != nullptr && !ReadSeriesWidth(html)) {
                    report(Format("data-width=\"{}\" is not a number from 0 to {}: the default is kept", width->c_str(), UIChartComponent::kMaxWidth));
                }
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    const StringView name = attribute.name;
                    const auto is = [name](const char* known) { return name == known; };
                    // Badges, counters and window buttons are reported with those of anything else that makes no element
                    const bool read = std::any_of(std::begin(kSeriesOnlyAttributes), std::end(kSeriesOnlyAttributes), is) || name == "data-badge" || name == "data-counter" ||
                                      std::any_of(std::begin(kWindowButtonAttributes), std::end(kWindowButtonAttributes), is);
                    if (!read && (name == "title" || name.substr(0, 5) == "data-")) {
                        report(Format("{} does not apply to a series of data-widget=\"chart\"", attribute.name.c_str()));
                    }
                }
                if (html.HasAttribute("hidden") || style.displayNone || style.visibilityHidden) {
                    Note(&_report, "a series of data-widget=\"chart\" cannot be hidden: it is drawn");
                }
                if (style.gradient || !style.sprite.empty()) {
                    Note(&_report, "a series of data-widget=\"chart\" takes one colour as its background: a gradient or a picture is left out");
                }
                if (style.axisColor || style.gridColor || style.lowColor || style.highColor) {
                    Note(&_report, "-be-axis-color, -be-grid-color, -be-low-color and -be-high-color apply to the element with data-widget=\"chart\", not to its series");
                }
            }

            /// The icon and the tooltip of a button: `data-icon`, `data-icon-position` and `title` anywhere else, or with a value that is not understood, are reported
            void CheckIconAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool button = kind == WebKind::Button;
                if (!button) {
                    if (html.HasAttribute("data-icon")) {
                        report("data-icon only applies to a <button>");
                    }
                    if (html.HasAttribute("data-icon-position")) {
                        report("data-icon-position only applies to a <button>");
                    }
                    if (html.HasAttribute("title")) {
                        report("title only applies to a <button> (it becomes the tooltip): it is left out here");
                    }
                    return;
                }
                const String* icon = html.FindAttribute("data-icon");
                if (icon != nullptr && icon->empty()) {
                    report("data-icon needs the name of a sprite: no icon is drawn");
                }
                if (const String* position = html.FindAttribute("data-icon-position")) {
                    if (icon == nullptr || icon->empty()) {
                        report("data-icon-position has no effect without data-icon");
                    }
                    if (!IconPlacementOf(*position)) {
                        report(Format("data-icon-position=\"{}\" is not supported (\"left\" or \"above\"): the default (left) is kept", position->c_str()));
                    } else if (icon != nullptr && !icon->empty() && StringView(IconPlacementOf(*position)) == "Above") {
                        report("data-icon-position=\"above\" is not supported on a <button> yet: the icon is put left of the caption");
                    }
                }
            }

            /// The placement a `data-icon-position` names
            [[nodiscard]] static const char* IconPlacementOf(const String& position) {
                const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(position));
                if (lower == "left") {
                    return "Left";
                }
                return lower == "above" ? "Above" : nullptr;
            }

            /// The attributes of an `<input>`: one it cannot honour, and one of a field anywhere else, are reported
            void CheckInputAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (kind != WebKind::Input) {
                    for (const char* attribute : {"placeholder", "maxlength", "data-filter", "data-allowed"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an <input>", attribute));
                        }
                    }
                    return;
                }
                if (const String* type = html.FindAttribute("type"); type != nullptr && !type->empty() && AsciiText::ToLowerString(*type) != "text") {
                    report(Format("<input type=\"{}\"> is not supported (only text): it is read as a text field", type->c_str()));
                }
                if (html.HasAttribute("value")) {
                    report("value is not supported on an <input>: the value of a field is the variable data-bind names");
                }
                for (const char* attribute : {"readonly", "pattern"}) {
                    if (html.HasAttribute(attribute)) {
                        report(Format("{} is not supported on an <input>", attribute));
                    }
                }
                if (const String* limit = html.FindAttribute("maxlength"); limit != nullptr && !ReadMaxLength(html)) {
                    report(Format("maxlength=\"{}\" is not a whole number from 1 to {}: no limit is set", limit->c_str(), UITextEdit::kMaxBytes));
                }
                if (const String* filter = html.FindAttribute("data-filter"); filter != nullptr && !FilterOf(*filter)) {
                    report(Format("data-filter=\"{}\" is not supported (\"digits\", \"latin\" or \"latin-digits\"): every character is let in", filter->c_str()));
                }
            }

            [[nodiscard]] static Optional<float> ReadMaxLength(const UIHtmlNode& html) {
                const auto number = ReadNumber(html, "maxlength", 1.0f);
                if (!number || *number > static_cast<float>(UITextEdit::kMaxBytes) || std::floor(*number) != *number) {
                    return std::nullopt;
                }
                return number;
            }

            [[nodiscard]] static Optional<UITextFilter> FilterOf(const String& name) {
                const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(name));
                for (const FilterName& entry : kFilterNames) {
                    if (lower == entry.name) {
                        return entry.filter;
                    }
                }
                return std::nullopt;
            }

            [[nodiscard]] static Optional<UIBadgeKind> BadgeKindOf(const String& kind) {
                const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(kind));
                if (lower == "dot") {
                    return UIBadgeKind::Dot;
                }
                if (lower == "count") {
                    return UIBadgeKind::Count;
                }
                return std::nullopt;
            }

            /// `data-badge` goes on any element, `data-counter` on one that has a text component
            void CheckComponentAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const String* badge = html.FindAttribute("data-badge");
                if (badge != nullptr && badge->empty()) {
                    report("data-badge needs the name of a variable: no badge is made");
                }
                if (const String* badgeKind = html.FindAttribute("data-badge-kind")) {
                    if (badge == nullptr) {
                        report("data-badge-kind only applies to an element with data-badge");
                    } else if (!BadgeKindOf(*badgeKind)) {
                        report(Format("data-badge-kind=\"{}\" is not supported (\"dot\" or \"count\"): the default (dot) is kept", badgeKind->c_str()));
                    }
                }
                const String* counter = html.FindAttribute("data-counter");
                if (counter != nullptr && !IsTextKind(kind)) {
                    report(
                        Format("data-counter needs an element with a text (a text element, a <button> or a toggle; an empty <div> with no background-image or overflow): it is left out on this <{}>",
                               html.tag.c_str()));
                } else if (counter != nullptr && counter->empty()) {
                    report("data-counter needs the name of a variable: no counter is made");
                }
                if (const String* time = html.FindAttribute("data-counter-time")) {
                    if (counter == nullptr) {
                        report("data-counter-time only applies to an element with data-counter");
                    } else if (!ReadNumber(html, "data-counter-time", 0.0f)) {
                        report(Format("data-counter-time=\"{}\" is not a number of seconds, 0 or more: the default is kept", time->c_str()));
                    }
                }
            }

            /// Nothing reads a `data-*` of `<html>` or `<body>`; those of kElementOnlyAttributes are ReportUnreadComponent's
            void ReportDataOfTransparent(const UIHtmlNode& html) {
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    if (StringView(attribute.name).substr(0, kDataPrefix.size()) == kDataPrefix && !IsElementOnly(attribute.name)) {
                        _report.AddOnce(kHtmlSource, html.line, Format("{} on <{}> is left out: nothing reads it there", UIText::Excerpt(attribute.name).c_str(), html.tag.c_str()));
                    }
                }
            }

            [[nodiscard]] static bool IsElementOnly(StringView name) {
                return std::any_of(std::begin(kElementOnlyAttributes), std::end(kElementOnlyAttributes), [name](const char* known) { return name == known; });
            }

            /// What the text of a label, a button or a toggle drops of the elements inside it: all but their characters
            void ReportInlineContent(int htmlIndex, const char* owner) {
                const DeclarationList inherited = LastInherited(_baseStyles[htmlIndex]);
                for (const int child : _document.nodes[htmlIndex].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement() || IsIgnoredTag(html.tag)) {
                        continue;
                    }
                    const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                    if (!IsInlineTag(html.tag)) {
                        report(Format("a <{}> inside the text of a <{}> makes no element: only its characters are taken", html.tag.c_str(), owner));
                        continue;
                    }
                    for (const UIHtmlAttribute& attribute : html.attributes) {
                        const StringView name = attribute.name;
                        const bool lost = name == "id" || name == "hidden" || name == "title" || (name.substr(0, kDataPrefix.size()) == kDataPrefix && !IsElementOnly(name));
                        if (lost) {
                            report(Format("{} on a <{}> inside the text of a <{}> is left out: it makes no element", UIText::Excerpt(name).c_str(), html.tag.c_str(), owner));
                        }
                    }
                    if (HasOwnStyle(child, inherited)) {
                        report(Format("the style of a <{}> inside the text of a <{}> is not applied: a text has one style", html.tag.c_str(), owner));
                    }
                    ReportInlineContent(child, owner);
                }
            }

            /// The declaration of each inherited property that wins in @p list, a value that is not understood winning nothing: what an element inside takes unless it says otherwise
            [[nodiscard]] static DeclarationList LastInherited(const DeclarationList& list) {
                DeclarationList last;
                for (auto it = list.rbegin(); it != list.rend(); ++it) {
                    const UICssDeclaration* declaration = *it;
                    const bool later = std::any_of(last.begin(), last.end(), [declaration](const UICssDeclaration* kept) { return kept->property == declaration->property; });
                    if (later || !IsInherited(declaration->property)) {
                        continue;
                    }
                    Resolved scratch;
                    if (ApplyDeclaration(scratch, *declaration) == ApplyResult::Applied) {
                        last.push_back(declaration);
                    }
                }
                return last;
            }

            /// Whether a declaration of the element's `style` or of any rule that can match it (in any `@media` block, pseudo-class or state) would change how it looks.
            /// No cascade has paid for this, so it takes its steps from the same total (UIWebCompiler::kMaxCascadeWork)
            [[nodiscard]] bool HasOwnStyle(int htmlIndex, const DeclarationList& inherited) {
                const auto changes = [&inherited](const UICssDeclaration& declaration) { return ChangesInline(inherited, declaration); };
                if (std::any_of(_inlineStyles[htmlIndex].begin(), _inlineStyles[htmlIndex].end(), changes)) {
                    return true;
                }
                if (!SpendCascadeWork(_sheet.rules.size())) {
                    return false;
                }
                _everyStateOn = true;
                const bool styled = std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [&](const UICssRule& rule) {
                    const bool matched =
                        std::any_of(rule.selectors.begin(), rule.selectors.end(), [&](const UICssSelector& selector) { return SpendCascadeWork(1) && MatchesSelector(htmlIndex, selector); });
                    return matched && SpendCascadeWork(rule.declarations.size()) && std::any_of(rule.declarations.begin(), rule.declarations.end(), changes);
                });
                _everyStateOn = false;
                return styled;
            }

            [[nodiscard]] static bool ChangesInline(const DeclarationList& inherited, const UICssDeclaration& declaration) {
                Resolved scratch;
                if (ApplyDeclaration(scratch, declaration) != ApplyResult::Applied || IsReset(declaration.property, declaration.value)) {
                    return false;
                }
                if (!IsInherited(declaration.property)) {
                    return true;
                }
                const auto above = std::find_if(inherited.begin(), inherited.end(), [&](const UICssDeclaration* kept) { return kept->property == declaration.property; });
                return above == inherited.end() || !AsciiText::EqualsIgnoreCase((*above)->value, declaration.value);
            }

            /// A badge or a counter written on what becomes no element would be lost in silence
            void ReportUnreadComponent(const UIHtmlNode& html) {
                for (const char* attribute : kElementOnlyAttributes) {
                    if (html.HasAttribute(attribute)) {
                        _report.AddOnce(kHtmlSource, html.line,
                                        Format("{} on a <{}> that makes no element of its own (<html>, <body>, or inside a text or a control) is left out", attribute, html.tag.c_str()));
                    }
                }
            }

            /// The same for everything inside an element whose children are not read
            void ReportUnreadComponentsInside(int htmlIndex) {
                for (const int child : _document.nodes[htmlIndex].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (html.IsElement()) {
                        ReportUnreadComponent(html);
                        ReportUnreadComponentsInside(child);
                    }
                }
            }

            /// `data-open` and `data-close` go on what has no click of its own but a button's; `data-dim-time` and `data-preview` on a layer of windows
            void CheckWindowAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool clickable = kind == WebKind::Button || kind == WebKind::Group || kind == WebKind::Panel || kind == WebKind::Label || kind == WebKind::Image;
                for (const char* attribute : kWindowButtonAttributes) {
                    const String* window = html.FindAttribute(attribute);
                    if (window == nullptr) {
                        continue;
                    }
                    if (!clickable) {
                        report(Format("{} only applies to a <button> or a plain element (a <div>, a text or an <img>): it is left out here", attribute));
                    } else if (window->empty()) {
                        report(Format("{} needs the id of a window", attribute));
                    }
                }
                if (kind != WebKind::Windows) {
                    for (const char* attribute : {"data-dim-time", "data-preview"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"windows\"", attribute));
                        }
                    }
                } else if (const String* time = html.FindAttribute("data-dim-time"); time != nullptr && !ReadNumber(html, "data-dim-time", 0.0f)) {
                    report(Format("data-dim-time=\"{}\" is not a number of seconds, 0 or more: the default is kept", time->c_str()));
                }
            }

            /// `data-widget` and the `data-*` attributes of the widgets outside the places that understand them are reported, never dropped in silence
            void CheckWidgetAttributes(int htmlIndex, WebKind kind, TableRole role, int parent) {
                const UIHtmlNode& html = _document.nodes[htmlIndex];
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool widget = IsWidgetKind(kind);
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    if (StringView(attribute.name).substr(0, kDataPrefix.size()) == kDataPrefix && !IsKeyOf(kDataAttributes, attribute.name)) {
                        report(Format("{} is not supported: nothing reads it", UIText::Excerpt(attribute.name).c_str()));
                    }
                }
                if (const String* name = html.FindAttribute(kWidgetAttribute)) {
                    if (!widget) {
                        report(WidgetKindOf(*name) ? Format("data-widget=\"{}\" on a <{}> is left out: it belongs on a <div>", name->c_str(), html.tag.c_str())
                                                   : Format("data-widget=\"{}\" is not supported (the widgets are \"segmented\", \"toggle\", \"slider\", \"progress\", \"pages\", \"list\", \"table\", "
                                                            "\"tree\", \"windows\" and \"chart\")",
                                                            name->c_str()));
                    }
                }
                if (!widget && kind != WebKind::Input && html.HasAttribute("data-bind")) {
                    report("data-bind only applies to an <input> or an element with data-widget=\"segmented\", \"toggle\", \"slider\", \"progress\", \"pages\", \"list\", \"table\" or \"tree\"");
                }
                if (kind == WebKind::Pages && !html.HasAttribute("data-bind")) {
                    report("data-widget=\"pages\" needs data-bind: without it only its first page is ever shown");
                }
                const bool row = IsClickableRow(role, kind);
                if (kind != WebKind::Button && !row && html.HasAttribute("data-value")) {
                    report("data-value only applies to a <button> or the row template of a table");
                } else if (row && html.HasAttribute("data-value") && !html.HasAttribute("data-action") && !html.HasAttribute("action")) {
                    report("data-value of a row template needs data-action: nothing says it");
                }
                if (html.HasAttribute("data-action") && kind != WebKind::Button && kind != WebKind::Toggle && kind != WebKind::Slider && kind != WebKind::Input && !row) {
                    report("data-action only applies to a <button>, an <input>, the row template of a table or an element with data-widget=\"toggle\" or \"slider\"");
                }
                CheckIconAttributes(html, kind);
                CheckInputAttributes(html, kind);
                CheckComponentAttributes(html, kind);
                CheckWindowAttributes(html, kind);
                CheckTableAttributes(html, kind, role, parent);
                CheckTreeAttributes(html, kind);
                CheckChartAttributes(html, kind);
                if (kind != WebKind::Toggle) {
                    for (const char* attribute : {"data-on", "data-off"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"toggle\"", attribute));
                        }
                    }
                }
                const bool ranged = kind == WebKind::Slider || kind == WebKind::Progress;
                for (const char* attribute : {"data-min", "data-max"}) {
                    if (!html.HasAttribute(attribute)) {
                        continue;
                    }
                    if (!ranged) {
                        report(Format("{} only applies to an element with data-widget=\"slider\" or \"progress\"", attribute));
                    } else if (!ReadNumber(html, attribute)) {
                        report(Format("{}=\"{}\" is not a number: the default is kept", attribute, html.FindAttribute(attribute)->c_str()));
                    }
                }
                if (html.HasAttribute("data-step")) {
                    if (kind != WebKind::Slider) {
                        report("data-step only applies to an element with data-widget=\"slider\"");
                    } else if (!ReadNumber(html, "data-step", 0.0f)) {
                        report(Format("data-step=\"{}\" is not a number of 0 or more: the default (a continuous slider) is kept", html.FindAttribute("data-step")->c_str()));
                    }
                }
                if (kind == WebKind::Progress && html.HasAttribute("disabled")) {
                    report("disabled does not apply to a progress bar: it takes no input");
                }
                if ((kind == WebKind::Slider || kind == WebKind::Progress) && !IsEmptyContent(htmlIndex)) {
                    report("a slider or progress bar shows no content: what is inside it is left out");
                }
            }

            [[nodiscard]] static bool IsClickableRow(TableRole role, WebKind kind) {
                return role == TableRole::Row && (kind == WebKind::Group || kind == WebKind::Panel);
            }

            /// What a person presses without it being a control of HTML: a header cell of a table, its row template with an action, and the row template of a tree
            [[nodiscard]] bool IsPressablePart(int index) const {
                const WebNode& node = _nodes[index];
                const UIHtmlNode& html = _document.nodes[node.html];
                return node.role == TableRole::HeaderCell || (IsClickableRow(node.role, node.kind) && (html.HasAttribute("data-action") || html.HasAttribute("action"))) || IsTreeRow(node);
            }

            [[nodiscard]] bool IsTreeRow(const WebNode& node) const {
                return node.parent != -1 && _nodes[node.parent].kind == WebKind::Tree && (node.kind == WebKind::Group || node.kind == WebKind::Panel);
            }

            /// The part of a table the next child of node @p parent is, by its place
            [[nodiscard]] TableRole TableRoleOf(int parent) const {
                if (parent == -1) {
                    return TableRole::None;
                }
                const WebNode& above = _nodes[parent];
                if (above.kind == WebKind::Table) {
                    return above.children.empty() ? TableRole::Header : above.children.size() == 1 ? TableRole::Row : TableRole::None;
                }
                if (above.role == TableRole::Header) {
                    return TableRole::HeaderCell;
                }
                return above.role == TableRole::Row ? TableRole::RowCell : TableRole::None;
            }

            /// `data-sort`, `data-sort-action` and `data-select` on a table, `data-sort-key` and `data-resizable` on its header cells; @p parent is the node the element is in
            void CheckTableAttributes(const UIHtmlNode& html, WebKind kind, TableRole role, int parent) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (kind != WebKind::Table) {
                    for (const char* attribute : {"data-sort", "data-sort-action"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"table\"", attribute));
                        }
                    }
                    if (kind != WebKind::Tree && html.HasAttribute("data-select")) {
                        report("data-select only applies to an element with data-widget=\"table\" or \"tree\"");
                    }
                }
                if (role != TableRole::HeaderCell) {
                    for (const char* attribute : {"data-sort-key", "data-resizable"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to a header cell of data-widget=\"table\" (a child of its first element)", attribute));
                        }
                    }
                    return;
                }
                const UIHtmlNode& table = _document.nodes[_nodes[_nodes[parent].parent].html];
                if (html.HasAttribute("data-sort-key") && !table.HasAttribute("data-sort-action")) {
                    report("data-sort-key needs data-sort-action on the table: a click asks for nothing");
                }
                if (const String* resizable = html.FindAttribute("data-resizable"); resizable != nullptr && *resizable != "true" && *resizable != "false") {
                    report(Format("data-resizable=\"{}\" is not \"true\" or \"false\": the column stays resizable", resizable->c_str()));
                }
            }

            /// `data-select-action`, `data-multi`, `data-rename-action` and `data-indent` of a tree
            void CheckTreeAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (kind != WebKind::Tree) {
                    for (const char* attribute : {"data-select-action", "data-multi", "data-rename-action", "data-indent"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"tree\"", attribute));
                        }
                    }
                    return;
                }
                if (const String* multi = html.FindAttribute("data-multi"); multi != nullptr && !multi->empty() && *multi != "true" && *multi != "false") {
                    report(Format("data-multi=\"{}\" is not \"true\" or \"false\": the choice stays multiple", multi->c_str()));
                }
                if (const String* indent = html.FindAttribute("data-indent"); indent != nullptr && !ReadNumber(html, "data-indent", 0.0f)) {
                    report(Format("data-indent=\"{}\" is not a number of 0 or more: the default is kept", indent->c_str()));
                }
            }

            void AddNode(int htmlIndex, int parent, const Vector<DeclarationList>& base) {
                const UIHtmlNode& html = _document.nodes[htmlIndex];
                WebNode node;
                node.html = htmlIndex;
                node.parent = parent;
                node.role = TableRoleOf(parent);

                bool hasText = false;
                const bool onlyText = HoldsOnlyText(htmlIndex, hasText);
                const Optional<WebKind> widget = WidgetOf(html);
                if (widget) {
                    node.kind = *widget;
                    if (node.kind == WebKind::Segmented && !Resolve(base[htmlIndex]).flex) {
                        _report.AddOnce(kHtmlSource, html.line, "a data-widget=\"segmented\" group needs display: flex (it lays its buttons out as a row or a column)");
                    }
                } else if (html.tag == "button") {
                    node.kind = WebKind::Button;
                } else if (html.tag == "img") {
                    node.kind = WebKind::Image;
                } else if (html.tag == "input") {
                    node.kind = WebKind::Input;
                } else if (onlyText && (HasDirectText(htmlIndex) || (IsLabelTag(html.tag) && (hasText || IsEmptyContent(htmlIndex))))) {
                    node.kind = WebKind::Label;
                } else {
                    const Resolved resolved = Resolve(base[htmlIndex]);
                    node.kind = ScrollAxisOf(resolved) ? WebKind::Scroll : resolved.sprite.empty() ? WebKind::Group : WebKind::Panel;
                    // The number is the text of an empty box, unless the box is something else: a text has no picture and does not scroll
                    if (node.kind == WebKind::Group && html.HasAttribute("data-counter") && IsContainerTag(html.tag) && IsEmptyContent(htmlIndex)) {
                        node.kind = WebKind::Label;
                    }
                    if (!IsContainerTag(html.tag) && !IsLabelTag(html.tag)) {
                        _report.AddOnce(kHtmlSource, html.line, Format("<{}> is not supported, it is read as a <div>", html.tag.c_str()));
                    }
                }
                CheckWidgetAttributes(htmlIndex, node.kind, node.role, parent);
                if ((node.role == TableRole::Header || node.role == TableRole::Row) && node.kind != WebKind::Group && node.kind != WebKind::Panel) {
                    _report.AddOnce(kHtmlSource, html.line, "the header row and the row template of data-widget=\"table\" are plain elements that hold one element per column");
                }
                if (IsTextKind(node.kind)) {
                    GatherText(htmlIndex, node.text);
                    node.text = CollapseWhitespace(node.text);
                }
                if (const String* id = html.FindAttribute("id")) {
                    node.name = *id;
                    if (!id->empty() && !_usedNames.insert(*id).second) {
                        _report.AddOnce(kHtmlSource, html.line, Format("the id '{}' is used twice: a variant finds the first element only", id->c_str()));
                    }
                }

                if (parent != -1 && _nodes[parent].kind == WebKind::Pages && node.name.empty()) {
                    _report.AddOnce(kHtmlSource, html.line, "a page of data-widget=\"pages\" needs an id: the id is the value of the variable that shows it");
                }
                if (parent != -1 && _nodes[parent].kind == WebKind::Windows && node.name.empty()) {
                    _report.AddOnce(kHtmlSource, html.line, "a window of data-widget=\"windows\" needs an id: without one nothing opens it");
                }

                if (node.kind == WebKind::Chart) {
                    node.series = GatherSeries(htmlIndex, base);
                }

                const int index = static_cast<int>(_nodes.size());
                _nodes.push_back(std::move(node));
                if (parent != -1) {
                    _nodes[parent].children.push_back(index);
                }
                if (ReadsChildren(_nodes[index].kind)) {
                    BuildTree(htmlIndex, index, base);
                } else {
                    ReportUnreadComponentsInside(htmlIndex);
                }
                if (IsTextKind(_nodes[index].kind)) {
                    ReportInlineContent(htmlIndex, html.tag.c_str());
                }
                if (_nodes[index].kind == WebKind::List || _nodes[index].kind == WebKind::Tree) {
                    CheckItemTemplate(index, html.line);
                }
                if (_nodes[index].kind == WebKind::Windows) {
                    CheckPreview(index, html);
                }
                if (_nodes[index].kind == WebKind::Table) {
                    CheckTableParts(index, html.line);
                }
            }

            void CheckTableParts(int index, int line) {
                const Vector<int>& parts = _nodes[index].children;
                if (parts.size() != 2) {
                    _report.AddOnce(kHtmlSource, line, Format("data-widget=\"table\" takes two elements, the header row and the row template, not {}: further ones are never shown", parts.size()));
                }
                if (parts.size() >= 2) {
                    const size_t columns = _nodes[parts[0]].children.size();
                    const size_t cells = _nodes[parts[1]].children.size();
                    if (columns != cells) {
                        _report.AddOnce(kHtmlSource, line, Format("the row template of data-widget=\"table\" has {} cells for the {} columns of the header row", cells, columns));
                    }
                }
            }

            void CheckPreview(int index, const UIHtmlNode& html) {
                const String* preview = html.FindAttribute("data-preview");
                const auto& windows = _nodes[index].children;
                if (preview != nullptr && std::none_of(windows.begin(), windows.end(), [&](int child) { return _nodes[child].name == *preview; })) {
                    _report.AddOnce(kHtmlSource, html.line, Format("data-preview=\"{}\" names no window of this element", preview->c_str()));
                }
            }

            /// A list and a tree show copies of their first element child and nothing else of what is inside them
            void CheckItemTemplate(int index, int line) {
                const bool tree = _nodes[index].kind == WebKind::Tree;
                const char* widget = tree ? "tree" : "list";
                const char* role = tree ? "row" : "item";
                const Vector<int>& elements = _nodes[index].children;
                if (elements.empty()) {
                    _report.AddOnce(kHtmlSource, line, Format("data-widget=\"{}\" needs an element inside it, the {} template: nothing is shown", widget, role));
                    return;
                }
                if (elements.size() > 1) {
                    _report.AddOnce(kHtmlSource, line, Format("data-widget=\"{}\" shows copies of its first element only, the {} template: the others are never shown", widget, role));
                }
                const WebNode& first = _nodes[elements.front()];
                if (tree && !IsTreeRow(first)) {
                    _report.AddOnce(kHtmlSource, _document.nodes[first.html].line,
                                    "the row template of data-widget=\"tree\" is a plain element that holds what a row shows: a text, picture or control of its own is not indented");
                }
            }

            // ---- the attributes ----

            /// The attributes of node @p index when @p styles are in effect. @p report is null when the same node is built again for a variant or a state
            [[nodiscard]] Attrs BuildAttrs(int index, const Vector<DeclarationList>& styles, UIWebReport* report) const {
                const WebNode& node = _nodes[index];
                const UIHtmlNode& html = _document.nodes[node.html];
                Resolved r = Resolve(styles[node.html]);
                Attrs attrs;
                // A layer of windows fills its parent unless the style places or sizes it
                if (node.kind == WebKind::Windows && r.anchor.empty() && !r.left && !r.top && !r.right && !r.bottom && !r.width && !r.height) {
                    r.anchor = "Stretch";
                }

                if (r.displayNone || r.visibilityHidden || html.HasAttribute("hidden")) {
                    attrs.Set("visible", "false");
                }
                if (r.flex) {
                    attrs.Set("layout", "Stack");
                }

                AddPosition(attrs, r, report);
                AddSize(attrs, r, node.kind);

                if (r.flexGrow && *r.flexGrow != 0.0f) {
                    attrs.Set("flex", Number(*r.flexGrow));
                }
                AddStack(attrs, r, report);

                if ((IsTextKind(node.kind) || node.kind == WebKind::Input || node.kind == WebKind::Chart) && r.fontSize) {
                    attrs.Set("fontSize", Number(*r.fontSize));
                }
                // A gradient replaces the background color (CSS paints the image over the color); its start is the `color` of the element
                const bool hasFill = r.gradient ? r.gradient->start.IsVisible() : (r.background && r.background->IsVisible());
                if (r.gradient) {
                    attrs.Set("color", UIText::FormatColorRef(r.gradient->start));
                } else if (hasFill) {
                    attrs.Set("color", UIText::FormatColorRef(*r.background));
                }
                AddBox(attrs, r, node.kind, report);
                AddTransition(attrs, r, report);
                // A panel takes clicks by itself; any other element does when it is a visible plate, and `pointer-events` decides when it is said.
                // A button, a toggle, a slider and an input are interactive already, which is hit-testable, and a progress bar takes no input at all, so they are left alone
                const bool defaultBlocks = node.kind == WebKind::Panel || node.kind == WebKind::Scroll || node.kind == WebKind::List || node.kind == WebKind::Table || node.kind == WebKind::Tree;
                // A table's pressable parts are hit-testable by their component: a fill says nothing, so a state rule that gives them one is not a change of it
                const bool blocks = r.pointerEvents.value_or(defaultBlocks || (hasFill && !IsPressablePart(index)));
                const bool ownsInput = node.kind == WebKind::Button || node.kind == WebKind::Toggle || node.kind == WebKind::Slider || node.kind == WebKind::Progress || node.kind == WebKind::Input;
                if (!ownsInput && blocks != defaultBlocks) {
                    attrs.Set("blocksInput", blocks ? "true" : "false");
                }
                if (r.pointerEvents && (node.kind == WebKind::Toggle || node.kind == WebKind::Slider || node.kind == WebKind::Progress)) {
                    Note(report, "pointer-events does not apply to a toggle, slider or progress bar: a toggle and a slider take input and a progress bar never does");
                }
                if (r.pointerEvents && node.kind == WebKind::Input) {
                    Note(report, "pointer-events does not apply to an <input>: it takes input");
                }

                switch (node.kind) {
                    case WebKind::Panel:
                        AddSprite(attrs, r, "sprite");
                        if (r.slice) {
                            attrs.Set("sliceBorder", UIText::FormatEdges(*r.slice));
                        }
                        break;
                    case WebKind::Image:
                        if (const String* src = html.FindAttribute("src")) {
                            attrs.Set("sprite", *src);
                        }
                        AddImageFit(attrs, r, report);
                        break;
                    case WebKind::Label:
                    case WebKind::Button:
                        AddText(attrs, r, node, html, report);
                        break;
                    case WebKind::Segmented:
                        AddBind(attrs, html);
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Pages:
                        AddBind(attrs, html);
                        break;
                    case WebKind::List:
                        AddBind(attrs, html);
                        DropListStack(attrs, report);
                        break;
                    case WebKind::Table:
                        AddBind(attrs, html);
                        AddAttribute(attrs, html, "data-sort", "sortBind");
                        AddAttribute(attrs, html, "data-sort-action", "sortAction");
                        AddAttribute(attrs, html, "data-select", "selectionBind");
                        DropTableStack(attrs, report);
                        break;
                    case WebKind::Tree:
                        AddBind(attrs, html);
                        AddTree(attrs, r, html, report);
                        break;
                    case WebKind::Windows:
                        AddNumber(attrs, html, "data-dim-time", "dimFade", 0.0f);
                        if (const String* preview = html.FindAttribute("data-preview")) {
                            attrs.Set("preview", *preview);
                        }
                        break;
                    case WebKind::Toggle:
                        AddText(attrs, r, node, html, report);
                        AddBind(attrs, html);
                        AddAction(attrs, html);
                        if (const String* on = html.FindAttribute("data-on")) {
                            attrs.Set("onValue", *on);
                        }
                        if (const String* off = html.FindAttribute("data-off")) {
                            attrs.Set("offValue", *off);
                        }
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Slider:
                        AddBind(attrs, html);
                        AddAction(attrs, html);
                        AddNumber(attrs, html, "data-min", "minValue");
                        AddNumber(attrs, html, "data-max", "maxValue");
                        AddNumber(attrs, html, "data-step", "step", 0.0f);
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Progress:
                        AddBind(attrs, html);
                        AddNumber(attrs, html, "data-min", "minValue");
                        AddNumber(attrs, html, "data-max", "maxValue");
                        break;
                    case WebKind::Input:
                        AddBind(attrs, html);
                        AddAction(attrs, html);
                        AddField(attrs, r, html, report);
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Chart:
                        AddChart(attrs, r, html, report);
                        AddSeriesColors(attrs, node, styles);
                        break;
                    case WebKind::Scroll:
                    case WebKind::Group:
                        break;
                }
                AddTablePart(index, styles, attrs, report);
                AddScroll(attrs, r, node.kind, html.tag, report);
                AddWidgetColors(attrs, r, node.kind, report);
                AddFieldColors(attrs, r, node.kind, report);
                AddChartColors(attrs, r, node.kind, report);
                AddBadge(attrs, r, html, report);
                AddWindowButton(attrs, html, node.kind);
                if (IsTextKind(node.kind)) {
                    AddCounter(attrs, html);
                }
                if (node.kind == WebKind::Toggle) {
                    AddDerivedSwitchColors(attrs, r, report);
                }
                AddStatesBinding(attrs, node.html);
                if (node.kind == WebKind::Button && attrs.Find("icon") != nullptr) {
                    // The tint of the icon is `-be-icon-color`, else the colour of the text
                    if (const String* tint = attrs.Find("iconTint") != nullptr ? attrs.Find("iconTint") : attrs.Find("textColor")) {
                        attrs.Set("tint", String(*tint));
                    }
                }
                return attrs;
            }

            void AddStatesBinding(Attrs& attrs, int html) const {
                String bind;
                for (const UIWebDeclaredState& state : _states.declared[html]) {
                    if (state.variable.empty()) {
                        continue;
                    }
                    if (!bind.empty()) {
                        bind += ';';
                    }
                    bind += state.name;
                    bind += ':';
                    bind += state.variable;
                }
                if (!bind.empty()) {
                    attrs.Set("statesBind", std::move(bind));
                }
            }

            /// `opacity` and `transition`: the opacity and the state duration of the element, and the fields of the `UITransitionComponent` the writers make of the transition keys
            static void AddTransition(Attrs& attrs, const Resolved& r, UIWebReport* report) {
                if (r.opacity && *r.opacity != 1.0f) {
                    attrs.Set("opacity", Number(*r.opacity));
                }
                const TransitionValue* transition = r.transition ? &*r.transition : nullptr;
                const bool slides = transition != nullptr && transition->transform;
                if (!slides && (r.transitionScale || r.transitionSlide)) {
                    Note(report, "-be-transition-scale and -be-transition-slide only apply with `transform` in transition");
                }
                if (transition == nullptr || (!transition->fade && !slides)) {
                    if (r.transitionInput) {
                        Note(report, "-be-transition-input only applies with `opacity` or `transform` in transition");
                    }
                }
                if (transition == nullptr) {
                    return;
                }
                if (transition->state && *transition->state > 0.0f) {
                    attrs.Set("stateDuration", Number(*transition->state));
                }
                if (slides && !r.transitionScale && !r.transitionSlide) {
                    Note(report, "a `transform` transition needs -be-transition-scale or -be-transition-slide to say where it starts");
                }
                const float fade = transition->fade.value_or(0.0f);
                const float transform = slides && (r.transitionScale || r.transitionSlide) ? *transition->transform : 0.0f;
                const float duration = fade > 0.0f && !(transform > 0.0f && transition->transformFirst) ? fade : transform;
                if (duration <= 0.0f) {
                    return;
                }
                attrs.Set("duration", Number(duration));
                if (fade <= 0.0f) {
                    attrs.Set("fade", "false");
                }
                if (transform > 0.0f) {
                    if (r.transitionScale) {
                        attrs.Set("scaleFrom", Number(*r.transitionScale));
                    }
                    if (r.transitionSlide) {
                        attrs.Set("slideX", Number(r.transitionSlide->first));
                        attrs.Set("slideY", Number(r.transitionSlide->second));
                    }
                }
                if (transition->ease != EaseType::QuadOut) {
                    attrs.Set("ease", Format("{}", transition->ease));
                }
                if (r.transitionInput.value_or(false)) {
                    attrs.Set("inputDuringTransition", "true");
                }
            }

            static void AddBadge(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
                const String* bind = html.FindAttribute("data-badge");
                if (bind == nullptr || bind->empty()) {
                    if (r.badgeColor) {
                        Note(report, "-be-badge-color applies to an element with data-badge only");
                    }
                    return;
                }
                attrs.Set("badgeBind", *bind);
                if (const String* text = html.FindAttribute("data-badge-kind")) {
                    if (const auto kind = BadgeKindOf(*text); kind && *kind != UIBadgeKind::Dot) {
                        attrs.Set("badgeKind", Format("{}", *kind));
                    }
                }
                if (r.badgeColor) {
                    attrs.Set("badgeColor", UIText::FormatColorRef(*r.badgeColor));
                }
            }

            /// On a kind that may not have it the attribute was reported when the node was added
            static void AddWindowButton(Attrs& attrs, const UIHtmlNode& html, WebKind kind) {
                if (kind != WebKind::Button && kind != WebKind::Group && kind != WebKind::Panel && kind != WebKind::Label && kind != WebKind::Image) {
                    return;
                }
                for (size_t i = 0; i < std::size(kWindowButtonAttributes); ++i) {
                    if (const String* window = html.FindAttribute(kWindowButtonAttributes[i]); window != nullptr && !window->empty()) {
                        attrs.Set(kWindowButtonKeys[i].attribute, *window);
                    }
                }
            }

            static void AddCounter(Attrs& attrs, const UIHtmlNode& html) {
                if (const String* bind = html.FindAttribute("data-counter"); bind != nullptr && !bind->empty()) {
                    attrs.Set("counterBind", *bind);
                    AddNumber(attrs, html, "data-counter-time", "counterDuration", 0.0f);
                }
            }

            static void AddBind(Attrs& attrs, const UIHtmlNode& html) {
                if (const String* bind = html.FindAttribute("data-bind")) {
                    attrs.Set("bind", *bind);
                }
            }

            /// A list places its items itself: of the stack of `display: flex` only `spacing`, `padding` and `wrapChildren` (a grid) are its own
            static void DropListStack(Attrs& attrs, UIWebReport* report) {
                if (const String* align = attrs.Find("crossAlign"); align != nullptr && *align != "Stretch") {
                    Note(report, "align-items does not apply to data-widget=\"list\": its items start at the padding, and one with no size across fills the view");
                }
                for (const StringView key : {"layout", "direction", "crossAlign"}) {
                    attrs.Remove(key);
                }
            }

            /// The fields of a tree. `color` is what CSS paints a disclosure marker with; the rows are one column, so of the stack of `display: flex` only `spacing` and `padding` are its own
            static void AddTree(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
                AddAttribute(attrs, html, "data-select", "selectionBind");
                AddAttribute(attrs, html, "data-select-action", "selectAction");
                AddAttribute(attrs, html, "data-rename-action", "renameAction");
                if (const String* multi = html.FindAttribute("data-multi"); multi != nullptr && *multi != "false") {
                    attrs.Set("multiSelect", "true");
                }
                AddNumber(attrs, html, "data-indent", "indent", 0.0f);
                if (r.textColor) {
                    attrs.Set("arrowColor", UIText::FormatColorRef(*r.textColor));
                }
                const String* align = attrs.Find("crossAlign");
                if ((align != nullptr && *align != "Stretch") || attrs.Find("wrapChildren") != nullptr || (r.flex && r.flexDirection == "Horizontal")) {
                    Note(report, "align-items, flex-wrap and flex-direction: row do not apply to data-widget=\"tree\": its rows are one column, and one with no width fills the view");
                }
                for (const StringView key : {"layout", "direction", "crossAlign", "wrapChildren"}) {
                    attrs.Remove(key);
                }
            }

            static void AddAttribute(Attrs& attrs, const UIHtmlNode& html, StringView attribute, StringView key) {
                if (const String* text = html.FindAttribute(attribute)) {
                    attrs.Set(key, *text);
                }
            }

            /// A table and its two rows place their direct children themselves: of the stack of `display: flex` only `spacing` stays (the table's between rows, the header row's between columns)
            static void DropTableStack(Attrs& attrs, UIWebReport* report) {
                const String* align = attrs.Find("crossAlign");
                if ((align != nullptr && *align != "Stretch") || attrs.Find("padding") != nullptr || attrs.Find("wrapChildren") != nullptr) {
                    Note(report, "align-items, padding and flex-wrap do not apply to data-widget=\"table\", its header row or its row template: the table places their elements in its columns");
                }
                for (const StringView key : {"layout", "direction", "crossAlign", "padding", "wrapChildren"}) {
                    attrs.Remove(key);
                }
            }

            /// What the place of an element in a table adds to it or takes from it
            void AddTablePart(int index, const Vector<DeclarationList>& styles, Attrs& attrs, UIWebReport* report) const {
                const WebNode& node = _nodes[index];
                const UIHtmlNode& html = _document.nodes[node.html];
                if (node.role == TableRole::HeaderCell) {
                    attrs.Set(kColumnKey, "");
                    AddAttribute(attrs, html, "data-sort-key", kColumnFields[0].attribute);
                    if (const String* resizable = html.FindAttribute("data-resizable"); resizable != nullptr && *resizable == "false") {
                        attrs.Set(kColumnFields[1].attribute, *resizable);
                    }
                    return;
                }
                if (node.role == TableRole::RowCell) {
                    DropCellSize(index, attrs, report);
                    return;
                }
                if (node.role != TableRole::Header && node.role != TableRole::Row) {
                    return;
                }
                // The `direction` of a stack is written for a sideways one only: without it the style asks for a column
                if (attrs.Find("layout") != nullptr && attrs.Find("direction") == nullptr) {
                    Note(report, "flex-direction: column does not apply to the header row or the row template of a table: their elements are its columns");
                }
                DropTableStack(attrs, report);
                if (node.role == TableRole::Row) {
                    const int header = _nodes[node.parent].children.front();
                    const String* gap = attrs.Find("spacing");
                    if (gap != nullptr && Resolve(styles[_nodes[header].html]).gap.value_or(0.0f) != Resolve(styles[node.html]).gap.value_or(0.0f)) {
                        Note(report, "gap on the row template of a table is left out: the gap between columns is the header row's");
                    }
                    attrs.Remove("spacing");
                    if (IsClickableRow(node.role, node.kind)) {
                        AddRowClicker(attrs, html);
                    }
                }
            }

            /// A cell of a row is as wide as its column, so the sizes of its style say nothing; ones that differ from the header cell's are reported
            void DropCellSize(int index, Attrs& attrs, UIWebReport* report) const {
                const WebNode& row = _nodes[_nodes[index].parent];
                const Vector<int>& columns = _nodes[_nodes[row.parent].children.front()].children;
                const size_t column = static_cast<size_t>(std::find(row.children.begin(), row.children.end(), index) - row.children.begin());
                for (const StringView key : kColumnSizeKeys) {
                    const String* own = attrs.Find(key);
                    if (own == nullptr) {
                        continue;
                    }
                    // `report` is set for the base attributes only, and the header cells are built before the rows
                    const String* header = report != nullptr && column < columns.size() ? _baseAttrs[columns[column]].Find(key) : nullptr;
                    if (report != nullptr && (header == nullptr || *header != *own)) {
                        Note(report, "width, flex, min-width and max-width of a column are its header cell's: those of a cell of the row template are left out");
                    }
                    attrs.Remove(key);
                }
            }

            /// `data-action` and `data-value` of a row template: what picks a row (`value="$index"`)
            static void AddRowClicker(Attrs& attrs, const UIHtmlNode& html) {
                const String* action = html.FindAttribute("data-action");
                if (action == nullptr) {
                    action = html.FindAttribute("action");
                }
                if (action == nullptr) {
                    return;
                }
                attrs.Set(kRowClickerKeys[0].attribute, *action);
                AddAttribute(attrs, html, "data-value", kRowClickerKeys[1].attribute);
                if (html.HasAttribute("disabled")) {
                    attrs.Set(kRowClickerKeys[2].attribute, "true");
                }
            }

            /// `data-action`, or `action` as on a button
            static void AddAction(Attrs& attrs, const UIHtmlNode& html) {
                const String* action = html.FindAttribute("data-action");
                if (action == nullptr) {
                    action = html.FindAttribute("action");
                }
                if (action != nullptr) {
                    attrs.Set("action", *action);
                }
            }

            static void AddDisabled(Attrs& attrs, const UIHtmlNode& html) {
                if (html.HasAttribute("disabled")) {
                    attrs.Set("disabled", "true");
                }
            }

            /// A number attribute written as a number (`1.0` and `1` both give `1`); one that is not a number (or is below @p minimum) is left out and was reported when the node was added
            static void AddNumber(Attrs& attrs, const UIHtmlNode& html, StringView attribute, StringView key, float minimum = -FLT_MAX) {
                if (const auto number = ReadNumber(html, attribute, minimum)) {
                    attrs.Set(key, Number(*number));
                }
            }

            /// The box attributes: corners, border, gradient, shadow, glow, highlight and the shape of the parts; each only when set
            static void AddBox(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
                if (r.cornerRadius && !r.cornerRadius->IsZero()) {
                    attrs.Set("cornerRadius", UIText::FormatCorners(*r.cornerRadius));
                }
                const bool borderWanted = !r.borderHidden && r.borderWidth && *r.borderWidth > 0.0f;
                if (borderWanted && r.borderColor) {
                    attrs.Set("borderWidth", Number(*r.borderWidth));
                    attrs.Set("borderColor", UIText::FormatColorRef(*r.borderColor));
                } else if (borderWanted) {
                    Note(report, "a border needs a color: `border: 1px solid <color>` or `border-color`");
                }
                if (r.gradient) {
                    attrs.Set("gradientDirection", r.gradient->direction == UIGradientDirection::Horizontal ? "Horizontal" : "Vertical");
                    attrs.Set("gradientColor", UIText::FormatColorRef(r.gradient->end));
                }
                if (r.shadows && r.shadows->count > 0) {
                    // CSS paints the first layer on top, the engine paints the glow over the shadow
                    if (r.shadows->count == 1) {
                        attrs.Set("shadow", UIText::FormatShadow(r.shadows->layers[0], r.shadows->tokens[0]));
                    } else {
                        attrs.Set("glow", UIText::FormatShadow(r.shadows->layers[0], r.shadows->tokens[0]));
                        attrs.Set("shadow", UIText::FormatShadow(r.shadows->layers[1], r.shadows->tokens[1]));
                    }
                }
                if (r.highlight) {
                    attrs.Set("highlight", UIText::FormatColorRef(*r.highlight));
                }
                if (r.partShape) {
                    if (kind == WebKind::Toggle || kind == WebKind::Slider || kind == WebKind::Progress) {
                        if (*r.partShape == UIPartShape::Round) {
                            attrs.Set("partShape", "Round");
                        }
                    } else {
                        Note(report, "-be-shape applies to a toggle, slider or progress bar only");
                    }
                }
            }

            /// The engine-only colors of the parts of the widgets and of the thumb of a scroll view; on any other element they are reported
            static void AddWidgetColors(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
                const bool track = kind == WebKind::Toggle || kind == WebKind::Slider || kind == WebKind::Progress;
                const bool thumb = kind == WebKind::Toggle || kind == WebKind::Slider || kind == WebKind::Scroll || kind == WebKind::List || kind == WebKind::Table || kind == WebKind::Tree;
                if (r.trackColor) {
                    if (track) {
                        attrs.Set("trackColor", UIText::FormatColorRef(*r.trackColor));
                    } else {
                        Note(report, "-be-track-color applies to a toggle, slider or progress bar only");
                    }
                }
                if (r.fillColor) {
                    if (track) {
                        attrs.Set("fillColor", UIText::FormatColorRef(*r.fillColor));
                    } else {
                        Note(report, "-be-fill-color applies to a toggle, slider or progress bar only");
                    }
                }
                if (r.dimColor) {
                    if (kind == WebKind::Windows) {
                        attrs.Set("dimColor", UIText::FormatColorRef(*r.dimColor));
                    } else {
                        Note(report, "-be-dim-color applies to an element with data-widget=\"windows\" only");
                    }
                }
                if (r.iconColor && kind != WebKind::Button) {
                    Note(report, "-be-icon-color applies to a button only");
                }
                if (r.thumbColor) {
                    if (thumb) {
                        attrs.Set("thumbColor", UIText::FormatColorRef(*r.thumbColor));
                    } else {
                        Note(report, "-be-thumb-color applies to a toggle, slider or scroll view only (a progress bar has no thumb)");
                    }
                }
            }

            /// The off track and the thumb of a toggle followed the colour of its own text; the switch is a child that cannot see the caption, so the colours are written when the text
            /// is not white (step 3 of the content migration does the same). A colour the author gave stays; a theme token cannot be given an alpha, so it is the thumb only
            static void AddDerivedSwitchColors(Attrs& attrs, const Resolved& r, UIWebReport* report) {
                if (!r.textColor) {
                    return;
                }
                const auto given = [](const Optional<UIColor>& color) { return color && color->IsVisible(); };
                if (r.textColor->HasToken()) {
                    if (!given(r.trackColor)) {
                        Note(report, "a toggle whose text color is a theme token needs -be-track-color: its off track cannot be derived from a token");
                    }
                    if (!given(r.thumbColor)) {
                        attrs.Set("thumbColor", UIText::FormatColorRef(*r.textColor));
                    }
                    return;
                }
                if (ColorsEqual(*r.textColor, kWhite)) {  // the caption colour the switch component's own fallbacks assume
                    return;
                }
                if (!given(r.trackColor)) {
                    attrs.Set("trackColor", UIText::FormatColor(WithAlpha(*r.textColor, UISwitchComponent::kOffTrackAlpha)));
                }
                if (!given(r.thumbColor)) {
                    attrs.Set("thumbColor", UIText::FormatColorRef(*r.textColor));
                }
            }

            /// The four colors a text field alone has; on any other element they are reported
            static void AddFieldColors(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
                const auto add = [&](const Optional<UIColor>& color, const char* key, const char* property) {
                    if (!color) {
                        return;
                    }
                    if (kind == WebKind::Input) {
                        attrs.Set(key, UIText::FormatColorRef(*color));
                    } else {
                        Note(report, Format("{} applies to an <input> only", property));
                    }
                };
                add(r.placeholderColor, "placeholderColor", "-be-placeholder-color");
                add(r.selectionColor, "selectionColor", "-be-selection-color");
                add(r.caretColor, "caretColor", "caret-color");
                add(r.focusColor, "focusColor", "-be-focus-color");
            }

            /// The colors of a chart: of the parts it alone has (reported anywhere else) and its text, which is the CSS `color`
            static void AddChartColors(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
                const auto add = [&](const Optional<UIColor>& color, const char* key, const char* property) {
                    if (!color) {
                        return;
                    }
                    if (kind == WebKind::Chart) {
                        attrs.Set(key, UIText::FormatColorRef(*color));
                    } else {
                        Note(report, Format("{} applies to an element with data-widget=\"chart\" only", property));
                    }
                };
                add(r.axisColor, "axisColor", "-be-axis-color");
                add(r.gridColor, "gridColor", "-be-grid-color");
                add(r.lowColor, "lowColor", "-be-low-color");
                add(r.highColor, "highColor", "-be-high-color");
                if (kind == WebKind::Chart && r.textColor) {
                    attrs.Set("textColor", UIText::FormatColorRef(*r.textColor));
                }
            }

            /// The fields of the chart component that the `data-*` attributes and `pointer-events` give; a value that is not understood was reported when the node was added
            static void AddChart(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
                for (const ChartAttribute& entry : kChartNumbers) {
                    if (const auto number = ReadDouble(html, entry.attribute)) {
                        attrs.Set(entry.field, Format("{}", *number + 0.0));
                    }
                }
                for (const ChartAttribute& entry : kChartSwitches) {
                    if (const String* text = html.FindAttribute(entry.attribute); text != nullptr && (*text == "true" || *text == "false")) {
                        attrs.Set(entry.field, *text);
                    }
                }
                for (const ChartAttribute& entry : kChartTexts) {
                    if (const String* text = html.FindAttribute(entry.attribute); text != nullptr && !text->empty()) {
                        attrs.Set(entry.field, *text);
                    }
                }
                Optional<UIChartZoom> zoom;
                if (const String* text = html.FindAttribute(kChartZoomAttribute)) {
                    zoom = ZoomOf(*text);
                }
                if (zoom) {
                    attrs.Set("zoom", Format("{}", *zoom));
                }
                if (r.pointerEvents && !*r.pointerEvents) {
                    if (const String* readout = attrs.Find("readout"); readout != nullptr && *readout == "true") {
                        Note(report, "data-readout=\"true\" has no effect with pointer-events: none");
                    }
                    attrs.Set("readout", "false");
                    if (zoom && *zoom != UIChartZoom::None) {
                        Note(report, "pointer-events: none does not keep the pointer off a chart with data-zoom: it takes the wheel and a drag");
                    }
                }
            }

            /// The colour of a series is its own `background` (never inherited); without one the chart takes its palette
            void AddSeriesColors(Attrs& attrs, const WebNode& node, const Vector<DeclarationList>& styles) const {
                for (size_t i = 0; i < node.series.size(); ++i) {
                    const Resolved style = Resolve(styles[node.series[i]]);
                    if (!style.gradient && style.background && style.background->IsVisible()) {
                        attrs.Set(Format("{}{}", kSeriesColorKey, i + 1), UIText::FormatColorRef(*style.background));
                    }
                }
            }

            /// What the component of an `<input>` takes from the markup and the text properties; what a line under edit cannot show is reported
            static void AddField(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
                if (const String* placeholder = html.FindAttribute("placeholder"); placeholder != nullptr && !placeholder->empty()) {
                    attrs.Set("placeholder", *placeholder);
                }
                if (const auto limit = ReadMaxLength(html)) {
                    attrs.Set("maxLength", Number(*limit));
                }
                if (const String* name = html.FindAttribute("data-filter")) {
                    if (const auto filter = FilterOf(*name)) {
                        attrs.Set("filter", Format("{}", *filter));
                    }
                }
                if (const String* allowed = html.FindAttribute("data-allowed"); allowed != nullptr && !allowed->empty()) {
                    attrs.Set("allowed", *allowed);
                }
                AddFont(attrs, r);
                if (r.textColor) {
                    attrs.Set("textColor", UIText::FormatColorRef(*r.textColor));
                }
                if ((!r.textAlign.empty() && r.textAlign != "Left") || (!r.verticalAlign.empty() && r.verticalAlign != "Center")) {
                    Note(report, "text-align and vertical-align do not apply to an <input>: its line is left aligned and centred in the height");
                }
                if (r.textShadow || (r.textOutline && r.textOutline->width > 0.0f)) {
                    Note(report, "text-shadow and -be-text-outline do not apply to an <input>");
                }
                if (r.textOverflow == "Ellipsis" || r.textFit.value_or(false) || r.minFontSize) {
                    Note(report, "text-overflow, -be-text-fit and -be-min-font-size do not apply to an <input>: its line scrolls");
                }
            }

            static void AddFont(Attrs& attrs, const Resolved& r) {
                if (!r.fontPath.empty()) {
                    attrs.Set("font", r.fontPath);
                } else if (!r.fontFamily.empty()) {
                    attrs.Set("fontFamily", r.fontFamily);
                }
                if (r.fontWeight && *r.fontWeight != kFontWeightNormal) {
                    attrs.Set("fontWeight", Number(static_cast<float>(*r.fontWeight)));
                }
            }

            static void AddSprite(Attrs& attrs, const Resolved& r, StringView key) {
                if (!r.sprite.empty()) {
                    attrs.Set(key, r.sprite);
                }
            }

            static void Note(UIWebReport* report, String message) {
                if (report != nullptr) {
                    report->AddOnce(kCssSource, 0, std::move(message));
                }
            }

            static void AddPosition(Attrs& attrs, const Resolved& r, UIWebReport* report) {
                const bool explicitAnchor = !r.anchor.empty();
                // Without an anchor each axis is read alone: both sides and no size stretch it, both sides and a size keep the first side
                const bool pairX = r.left && r.right;
                const bool pairY = r.top && r.bottom;
                const bool stretchX = !explicitAnchor && pairX && !r.width;
                const bool stretchY = !explicitAnchor && pairY && !r.height;
                const bool toRight = r.right && !r.left;
                const bool toBottom = r.bottom && !r.top;
                String anchor = r.anchor;
                if (!explicitAnchor) {
                    anchor = stretchX && stretchY ? "Stretch" : toBottom ? (toRight ? "BottomRight" : "BottomLeft") : (toRight ? "TopRight" : "TopLeft");
                    if (pairX && r.width) {
                        Note(report, "right is ignored: the element has a width, so left places it");
                    }
                    if (pairY && r.height) {
                        Note(report, "bottom is ignored: the element has a height, so top places it");
                    }
                } else if (anchor != "Stretch" && ((pairX && !r.width) || (pairY && !r.height))) {
                    Note(report, "two opposite sides do not stretch an element with an explicit anchor: give it a size, leave the anchor out or use anchor: stretch");
                }
                if (anchor != "TopLeft" && (anchor == "Stretch" || (!stretchX && !stretchY))) {
                    attrs.Set("anchor", anchor);
                }
                const UIEdges margin = r.margin.value_or(UIEdges{});
                // The distance to each edge of the parent along a stretched axis: the offsets of an inset plus the margin
                const bool fillX = anchor == "Stretch" || stretchX;
                const bool fillY = anchor == "Stretch" || stretchY;
                UIEdges edges;
                if (fillX) {
                    edges.left = r.left.value_or(0.0f) + margin.left;
                    edges.right = r.right.value_or(0.0f) + margin.right;
                }
                if (fillY) {
                    edges.top = r.top.value_or(0.0f) + margin.top;
                    edges.bottom = r.bottom.value_or(0.0f) + margin.bottom;
                }
                if (!(edges == UIEdges{})) {
                    attrs.Set("margin", UIText::FormatEdges(edges));
                }
                if ((!fillX && (margin.left != 0.0f || margin.right != 0.0f)) || (!fillY && (margin.top != 0.0f || margin.bottom != 0.0f))) {
                    Note(report, "margin only applies to an element that fills its parent (inset on all sides, or anchor: stretch); use left, top, right, bottom or gap");
                }
                if (anchor == "Stretch") {
                    return;
                }
                if (stretchX || stretchY) {
                    const float pointX = toRight ? 1.0f : 0.0f;
                    const float pointY = toBottom ? 1.0f : 0.0f;
                    attrs.Set("anchorMin", UIText::FormatFraction2({stretchX ? 0.0f : pointX, stretchY ? 0.0f : pointY}));
                    attrs.Set("anchorMax", UIText::FormatFraction2({stretchX ? 1.0f : pointX, stretchY ? 1.0f : pointY}));
                    attrs.Set("pivot", UIText::FormatFraction2({stretchX ? 0.5f : pointX, stretchY ? 0.5f : pointY}));
                }
                // With an explicit anchor the two sides add up; without one the first of a pair wins
                const float x = explicitAnchor ? r.left.value_or(0.0f) - r.right.value_or(0.0f) : r.left ? *r.left : -r.right.value_or(0.0f);
                const float y = explicitAnchor ? r.top.value_or(0.0f) - r.bottom.value_or(0.0f) : r.top ? *r.top : -r.bottom.value_or(0.0f);
                if (!stretchX && x != 0.0f) {
                    attrs.Set("x", Number(x));
                }
                if (!stretchY && y != 0.0f) {
                    attrs.Set("y", Number(y));
                }
            }

            static void AddSize(Attrs& attrs, const Resolved& r, WebKind kind) {
                if (r.width) {
                    attrs.Set("width", UIText::FormatLength(*r.width));
                }
                if (r.height) {
                    attrs.Set("height", UIText::FormatLength(*r.height));
                }
                if (r.minWidth) {
                    attrs.Set("minWidth", UIText::FormatLength(*r.minWidth));
                }
                if (r.maxWidth) {
                    attrs.Set("maxWidth", UIText::FormatLength(*r.maxWidth));
                }
                if (r.minHeight) {
                    attrs.Set("minHeight", UIText::FormatLength(*r.minHeight));
                }
                if (r.maxHeight) {
                    attrs.Set("maxHeight", UIText::FormatLength(*r.maxHeight));
                }
                if (r.aspectRatio) {
                    attrs.Set("aspectRatio", Number(*r.aspectRatio));
                    if (r.objectFit == "cover" && kind != WebKind::Image) {
                        attrs.Set("aspectMode", "Fill");
                    }
                }
            }

            static void AddImageFit(Attrs& attrs, const Resolved& r, UIWebReport* report) {
                if (r.objectFit == "fill") {
                    attrs.Set("stretch", "true");
                } else if (r.objectFit == "cover") {
                    Note(report, "object-fit: cover is not supported on an <img>: it keeps its proportions inside the box (contain) or fills it (fill)");
                }
            }

            /// The axis `overflow` makes an element scroll along; nothing when neither axis says `auto` or `scroll`. A view has one axis, so where both are asked for it is the one the content
            /// runs along
            [[nodiscard]] static Optional<UIScrollAxis> ScrollAxisOf(const Resolved& r) {
                const bool alongX = r.overflowX.value_or(r.overflow) == OverflowMode::Scroll;
                const bool alongY = r.overflowY.value_or(r.overflow) == OverflowMode::Scroll;
                if (alongX != alongY) {
                    return alongX ? UIScrollAxis::Horizontal : UIScrollAxis::Vertical;
                }
                if (!alongX) {
                    return std::nullopt;
                }
                return ContentAxisOf(r);
            }

            /// The axis the content runs along: the direction of the flex row or column, crossed when it wraps, and downwards without `display: flex`
            [[nodiscard]] static UIScrollAxis ContentAxisOf(const Resolved& r) {
                const bool sideways = r.flex && (r.flexDirection != "Vertical") != r.wrapChildren.value_or(false);
                return sideways ? UIScrollAxis::Horizontal : UIScrollAxis::Vertical;
            }

            /// `overflow` and the `-be-scroll-*` properties. `scrollAxis` is set whatever the element became, so that a `@media` or a state rule that starts or stops the scrolling shows in the
            /// difference of the attributes and is reported; `Run` drops it from everything but a scroll view and a list before the output is written
            static void AddScroll(Attrs& attrs, const Resolved& r, WebKind kind, const String& tag, UIWebReport* report) {
                if (kind == WebKind::Table) {
                    AddTableScroll(attrs, r, report);
                    return;
                }
                const OverflowMode x = r.overflowX.value_or(r.overflow);
                const OverflowMode y = r.overflowY.value_or(r.overflow);
                const bool tree = kind == WebKind::Tree;
                const bool list = kind == WebKind::List || tree;
                Optional<UIScrollAxis> axis = ScrollAxisOf(r);
                if (tree) {
                    if (x == OverflowMode::Scroll && y != OverflowMode::Scroll) {
                        Note(report, "data-widget=\"tree\" scrolls down only: overflow-x is left out");
                    }
                    axis = UIScrollAxis::Vertical;
                } else if (list && !axis) {
                    axis = ContentAxisOf(r);  // a list scrolls whether the page says so or not
                }
                if (axis) {
                    attrs.Set("scrollAxis", Format("{}", *axis));
                } else if (x == OverflowMode::Hidden || y == OverflowMode::Hidden) {
                    Note(report, "overflow: hidden is not supported: only a scrolling element (overflow: auto or scroll) cuts its content");
                }
                if ((r.overflowX || r.overflowY) && x == OverflowMode::Scroll && y == OverflowMode::Scroll) {
                    Note(report, "a scroll view moves along one axis, not both: the one its content runs along is taken");
                }
                if (kind != WebKind::Scroll && !list) {
                    if (axis) {
                        Note(report, Format("overflow is left out on a <{}>: a button, a widget, an image, an input or a text does not scroll (put it in a <div> that does)", tag.c_str()));
                    }
                    if (r.scrollSnap || r.scrollBar) {
                        Note(report, "-be-scroll-snap and -be-scroll-bar apply to a scroll view only (overflow: auto or scroll)");
                    }
                    return;
                }
                if (r.scrollSnap && *r.scrollSnap != UIScrollSnap::None) {
                    attrs.Set("snap", Format("{}", *r.scrollSnap));
                }
                if (r.scrollBar && *r.scrollBar != UIScrollBarMode::Auto) {
                    attrs.Set("scrollBar", Format("{}", *r.scrollBar));
                }
            }

            /// A table scrolls its columns and its rows by itself, so `overflow` says nothing to it; of the `-be-scroll-*` properties it has the bar
            static void AddTableScroll(Attrs& attrs, const Resolved& r, UIWebReport* report) {
                if (r.scrollSnap) {
                    Note(report, "-be-scroll-snap does not apply to data-widget=\"table\": it does not snap");
                }
                if (r.scrollBar && *r.scrollBar != UIScrollBarMode::Auto) {
                    attrs.Set("scrollBar", Format("{}", *r.scrollBar));
                }
            }

            static void AddStack(Attrs& attrs, const Resolved& r, UIWebReport* report) {
                if (!r.flex) {
                    // A zero is what there is anyway: a universal reset says it of every element
                    const bool padded = r.padding && !(*r.padding == UIEdges{});
                    if (r.gap || padded || !r.flexDirection.empty() || r.wrapChildren || !r.alignItems.empty()) {
                        Note(report, "gap, padding, flex-direction, flex-wrap and align-items only apply to an element with display: flex");
                    }
                    return;
                }
                // CSS lays a flex container out as a row unless it says otherwise; the stack is a column unless it says otherwise
                const String direction = r.flexDirection.empty() ? String("Horizontal") : r.flexDirection;
                if (direction != "Vertical") {
                    attrs.Set("direction", direction);
                }
                if (r.gap && *r.gap != 0.0f) {
                    attrs.Set("spacing", Number(*r.gap));
                }
                if (r.padding && !(*r.padding == UIEdges{})) {
                    attrs.Set("padding", UIText::FormatEdges(*r.padding));
                }
                if (r.wrapChildren.value_or(false)) {
                    attrs.Set("wrapChildren", "true");
                }
                if (!r.alignItems.empty() && r.alignItems != "Start") {
                    attrs.Set("crossAlign", r.alignItems);
                }
            }

            static void AddText(Attrs& attrs, const Resolved& r, const WebNode& node, const UIHtmlNode& html, UIWebReport* report) {
                attrs.Set("text", node.text);
                AddFont(attrs, r);
                if (r.textOutline && r.textOutline->width > 0.0f) {
                    attrs.Set("textOutline", UIText::FormatTextOutline(r.textOutline->width, r.textOutline->color, r.textOutline->color.token));
                }
                if (r.textShadow) {
                    attrs.Set("textShadow", UIText::FormatTextShadow(r.textShadow->offsetX, r.textShadow->offsetY, r.textShadow->color, r.textShadow->color.token));
                }
                if (r.textColor) {
                    attrs.Set("textColor", UIText::FormatColorRef(*r.textColor));
                }
                if (!r.textAlign.empty()) {
                    attrs.Set("align", r.textAlign);
                }
                if (!r.verticalAlign.empty()) {
                    attrs.Set("verticalAlign", r.verticalAlign);
                }
                if (r.textFit.value_or(false)) {
                    attrs.Set("overflow", "AutoFit");
                } else if (!r.textOverflow.empty()) {
                    attrs.Set("overflow", r.textOverflow);
                }
                if (r.minFontSize) {
                    attrs.Set("minFontSize", Number(*r.minFontSize));
                }
                if (r.wrapText) {
                    attrs.Set("wrap", *r.wrapText ? "true" : "false");
                }
                if (r.lineHeightRatio) {
                    attrs.Set("lineSpacing", Number(*r.lineHeightRatio));
                } else if (r.lineHeightPixels) {
                    attrs.Set("lineSpacing", Number(*r.lineHeightPixels / r.fontSize.value_or(UITextPainter::kDefaultFontSize)));
                }
                if (node.kind == WebKind::Button) {
                    AddAction(attrs, html);
                    if (const String* value = html.FindAttribute("data-value")) {
                        attrs.Set("value", *value);
                    }
                    AddDisabled(attrs, html);
                    AddIcon(attrs, r, html, report);
                }
            }

            /// The icon, its placement and its colour, and the tooltip of a button; each only when set (a bad placement was reported when the node was added; a colour without an icon is reported
            /// here). A button has no placement: its icon is always left of the caption
            static void AddIcon(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
                const String* icon = html.FindAttribute("data-icon");
                if (icon != nullptr && !icon->empty()) {
                    attrs.Set("icon", *icon);
                    if (r.iconColor) {
                        attrs.Set("iconTint", UIText::FormatColorRef(*r.iconColor));
                    }
                } else if (r.iconColor) {
                    Note(report, "-be-icon-color has no effect on a button without data-icon");
                }
                if (const String* tooltip = html.FindAttribute("title"); tooltip != nullptr && !tooltip->empty()) {
                    attrs.Set("tooltip", *tooltip);
                }
            }

            // ---- variants and states ----

            /// The variants in the order they apply: the media blocks, then the sets of states, then each set within each media block. Each holds only what differs from what the ones
            /// before it give under its condition
            [[nodiscard]] Vector<VariantOutput> BuildVariants(const Vector<DeclarationList>& base) {
                Vector<int> medias;
                for (size_t m = 0; m < _sheet.medias.size(); ++m) {
                    const bool used = std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [m](const UICssRule& rule) { return rule.media == static_cast<int>(m); });
                    if (used && !_sheet.medias[m].alternatives.empty()) {
                        medias.push_back(static_cast<int>(m));
                    }
                }
                _stateDurations.resize(_nodes.size());
                Vector<VariantOutput> variants;
                for (const int media : medias) {
                    AddVariant(variants, base, media, nullptr);
                }
                for (const UIWebStateSet& states : _states.sets) {
                    AddVariant(variants, base, -1, &states);
                }
                for (const UIWebStateSet& states : _states.sets) {
                    for (const int media : medias) {
                        AddVariant(variants, base, media, &states);
                    }
                }
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (!_stateDurations[i].empty()) {
                        _baseAttrs[i].Set("stateDuration", std::move(_stateDurations[i]));
                    }
                }
                return variants;
            }

            /// Whether what holds under @p earlier holds wherever @p states are on
            [[nodiscard]] static bool IsPartOf(const UIWebStateSet* earlier, const UIWebStateSet* states) {
                return earlier == nullptr || (states != nullptr && eastl::includes(states->names.begin(), states->names.end(), earlier->names.begin(), earlier->names.end()));
            }

            void AddVariant(Vector<VariantOutput>& variants, const Vector<DeclarationList>& base, int media, const UIWebStateSet* states) {
                if (CascadeSpent()) {
                    return;
                }
                const auto styles = Cascade(media, CascadeState::None, states);
                Vector<Attrs> actual;
                actual.reserve(_nodes.size());
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    actual.push_back(BuildAttrs(static_cast<int>(i), styles, nullptr));
                    ReportUnshown(static_cast<int>(i), styles);
                }
                const bool repaints = ChangesFill(media, states);
                if (repaints) {
                    ApplyStates(media, states, actual);
                }
                // A cascade cut short would read as styles that were taken away
                if (CascadeSpent()) {
                    return;
                }

                Vector<Attrs> before = _baseAttrs;
                for (const VariantOutput& earlier : variants) {
                    if ((earlier.media != -1 && earlier.media != media) || !IsPartOf(earlier.states, states)) {
                        continue;
                    }
                    for (const Override& entry : earlier.overrides) {
                        for (const auto& [key, value] : entry.values) {
                            before[entry.node].Set(key, String(value));
                        }
                    }
                }

                if (!repaints) {
                    // The fills of the pseudo-classes are as they were: no cascade is spent on finding that out
                    for (size_t i = 0; i < _nodes.size(); ++i) {
                        for (const StringView key : kPseudoColorKeys) {
                            if (const String* color = before[i].Find(key)) {
                                actual[i].Set(key, String(*color));
                            }
                        }
                    }
                }

                VariantOutput variant{media, states, {}};
                const VariantInput input{media, states, base, styles};
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    Override entry = DiffForVariant(static_cast<int>(i), before[i], std::move(actual[i]), input);
                    if (!entry.values.empty()) {
                        variant.overrides.push_back(std::move(entry));
                    }
                }
                if (variant.overrides.empty()) {
                    return;
                }
                _report.variants += media == -1 ? 1 : _sheet.medias[media].alternatives.size();
                variants.push_back(std::move(variant));
            }

            /// Whether a rule that the media block or the states bring in can change a fill, so the fills of the pseudo-classes have to be found again
            [[nodiscard]] bool ChangesFill(int media, const UIWebStateSet* states) const {
                return std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [&](const UICssRule& rule) {
                    const bool ofMedia = media != -1 && rule.media == media;
                    if (!ofMedia && (states == nullptr || rule.media != -1 || !Names(rule, *states))) {
                        return false;
                    }
                    return std::any_of(rule.selectors.begin(), rule.selectors.end(), [](const UICssSelector& selector) { return selector.compounds.back().pseudo != UICssPseudo::None; }) ||
                           std::any_of(rule.declarations.begin(), rule.declarations.end(),
                                       [](const UICssDeclaration& declaration) { return StringView(declaration.property).substr(0, kBackgroundPrefix.size()) == kBackgroundPrefix; });
                });
            }

            /// Whether a selector of @p rule asks for one of @p states
            [[nodiscard]] static bool Names(const UICssRule& rule, const UIWebStateSet& states) {
                return std::any_of(rule.selectors.begin(), rule.selectors.end(), [&states](const UICssSelector& selector) {
                    return std::any_of(selector.compounds.begin(), selector.compounds.end(), [&states](const UICssCompound& compound) {
                        return std::any_of(compound.classes.begin(), compound.classes.end(),
                                           [&states](const String& className) { return eastl::find(states.names.begin(), states.names.end(), className) != states.names.end(); });
                    });
                });
            }

            /// Spells out in @p after what an absent attribute cannot say in a variant: a gradient made flat and a state color taken away are the fill itself
            static void CompleteForVariant(const Attrs& before, Attrs& after) {
                const String* color = after.Find("color");
                const String fill = color != nullptr ? *color : String(kNoColor);
                if (const String* direction = before.Find("gradientDirection"); direction != nullptr && after.Find("gradientDirection") == nullptr) {
                    after.Set("gradientDirection", String(*direction));
                    after.Set("gradientColor", String(fill));
                } else if (direction == nullptr && after.Find("gradientDirection") != nullptr) {
                    after.Remove("gradientColor");  // the direction is reported, and without one there is no gradient
                }
                for (const StringView key : kPseudoColorKeys) {
                    if (before.Find(key) != nullptr && after.Find(key) == nullptr) {
                        after.Set(key, String(fill));
                    }
                }
            }

            [[nodiscard]] Override DiffForVariant(int index, const Attrs& before, Attrs after, const VariantInput& input) {
                CompleteForVariant(before, after);
                Override entry;
                entry.node = index;
                auto consider = [&](StringView key) {
                    if (key == "iconTint") {
                        return;  // `tint` says it
                    }
                    // The text of a chart is its component's, which no variant reaches
                    const OverridableKey* overridable = key == "textColor" && _nodes[index].kind == WebKind::Chart ? nullptr : FindOverridable(key);
                    const String* was = before.Find(key);
                    const String* is = after.Find(key);
                    const StringView wasText = was ? StringView(*was) : (overridable ? overridable->defaultValue : StringView());
                    const StringView isText = is ? StringView(*is) : (overridable ? overridable->defaultValue : StringView());
                    if (wasText == isText) {
                        return;
                    }
                    if (overridable != nullptr) {
                        entry.values.emplace_back(String(key), String(isText));
                    } else if (!IsAccountedFor(index, key, after, input) && IsFirstChange(index, key, isText, input)) {
                        ReportFixed(key, input);
                    }
                };
                for (const auto& [key, value] : before.Entries()) {
                    consider(key);
                }
                for (const auto& [key, value] : after.Entries()) {
                    if (before.Find(key) == nullptr) {
                        consider(key);
                    }
                }
                // A new anchor or offset over the edges of the base would move the element by half (a filled one collapses), so its placement stays the base's
                const bool otherEdges = std::any_of(std::begin(kEdgeKeys), std::end(kEdgeKeys), [&](StringView key) {
                    const String* was = before.Find(key);
                    const String* is = after.Find(key);
                    return was == nullptr || is == nullptr ? was != is : *was != *is;
                });
                if (otherEdges) {
                    eastl::erase_if(entry.values, [](const Pair<String, String>& value) { return IsKeyOf(kPlacementKeys, value.first); });
                }
                const bool fades = std::any_of(entry.values.begin(), entry.values.end(), [](const Pair<String, String>& value) { return value.first == "opacity"; });
                if (fades && input.states != nullptr && input.media == -1 && _baseAttrs[index].Find("stateDuration") == nullptr && _stateDurations[index].empty()) {
                    const Resolved style = Resolve(input.styles[_nodes[index].html]);
                    if (style.transition && style.transition->fade.value_or(0.0f) > 0.0f) {
                        _stateDurations[index] = Number(*style.transition->fade);
                    }
                }
                return entry;
            }

            /// What no variant writes stays as the base has it, so a change that one media block or set of states brought shows again wherever they meet: only the first is reported
            [[nodiscard]] bool IsFirstChange(int index, StringView key, StringView value, const VariantInput& input) {
                const String change = Format("{} {} {}", index, String(key).c_str(), String(value).c_str());
                if (input.states == nullptr) {
                    _changedByMedia.insert(change);
                    return true;
                }
                const bool seen = input.media != -1 && _changedByMedia.find(change) != _changedByMedia.end();
                return _changedByStates.insert(change).second && !seen;
            }

            /// Whether a change of an attribute no variant writes is one the author did not ask for or one that is used otherwise, so there is nothing to report
            [[nodiscard]] bool IsAccountedFor(int index, StringView key, const Attrs& after, const VariantInput& input) {
                const Attrs& base = _baseAttrs[index];
                // A fill makes a plate take clicks by itself; only `pointer-events` asks for that
                if (key == "blocksInput") {
                    const int html = _nodes[index].html;
                    return Resolve(input.baseStyles[html]).pointerEvents == Resolve(input.styles[html]).pointerEvents;
                }
                if (input.states == nullptr) {
                    return false;
                }
                // The time a state eases by is the element's one, taken from the state rule when the element has none
                if (key == "stateDuration" && base.Find(key) == nullptr) {
                    const String* time = after.Find(key);
                    if (time == nullptr || input.media != -1) {
                        return true;
                    }
                    if (_stateDurations[index].empty()) {
                        _stateDurations[index] = *time;
                    }
                    return _stateDurations[index] == *time;
                }
                // A state rule that fades may say how long: the time is used, and no show or hide comes with it
                const String* wasOpacity = base.Find("opacity");
                const String* isOpacity = after.Find("opacity");
                const bool fades = (wasOpacity != nullptr ? *wasOpacity : String("1")) != (isOpacity != nullptr ? *isOpacity : String("1"));
                return fades && base.Find("duration") == nullptr && IsKeyOf(kTransitionKeys, key);
            }

            void ReportFixed(StringView key, const VariantInput& input) {
                if (input.states == nullptr) {
                    const UICssMedia& media = _sheet.medias[input.media];
                    _report.AddOnce(_sheet.sources[media.sourceId], media.line, Format("@media changes '{}': {}", String(key).c_str(), kVariantCan));
                    return;
                }
                String names;
                for (const String& name : input.states->names) {
                    names += names.empty() ? "" : ".";
                    names += name;
                }
                const UICssDeclaration& first = input.states->rule->declarations.front();
                _report.AddOnce(SourceOf(first), first.line, Format("a rule of the state '{}' changes '{}': {}", UIText::Excerpt(names).c_str(), String(key).c_str(), kVariantCan));
            }

            /// `:hover`, `:active`, `:disabled` and `:checked` of a button become its hoverColor, pressedColor, disabledColor and selectedColor; of an input the first three.
            /// Writes them into @p attrs, the attributes under the same @p media and @p states
            void ApplyStates(int media, const UIWebStateSet* states, Vector<Attrs>& attrs) {
                static const Pair<CascadeState, const char*> kStates[] = {
                    {CascadeState::Hover, "hoverColor"}, {CascadeState::Active, "pressedColor"}, {CascadeState::Disabled, "disabledColor"}, {CascadeState::Checked, "selectedColor"}};
                for (const auto& [state, colorKey] : kStates) {
                    const UICssPseudo pseudo = ToPseudo(state);
                    const bool used = std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [&](const UICssRule& rule) {
                        return std::any_of(rule.selectors.begin(), rule.selectors.end(), [&](const UICssSelector& selector) { return selector.compounds.back().pseudo == pseudo; });
                    });
                    if (!used) {
                        continue;
                    }
                    const auto styles = Cascade(media, state, states);
                    // A cascade cut short would read as styles that were taken away
                    const bool whole = !CascadeSpent();
                    for (size_t i = 0; i < _nodes.size(); ++i) {
                        const int index = static_cast<int>(i);
                        ReportUnshown(index, styles);
                        const Attrs stateAttrs = BuildAttrs(index, styles, nullptr);
                        Attrs& plain = attrs[i];
                        const WebKind kind = _nodes[i].kind;
                        // The pressable parts of a table show their states as a button does: `:checked` is the sorted column and the chosen row
                        const bool buttonLike = kind == WebKind::Button || IsPressablePart(index) || (kind == WebKind::Input && state != CascadeState::Checked);
                        for (const auto& [key, value] : stateAttrs.Entries()) {
                            const String* before = plain.Find(key);
                            if (key == "tint" || (before != nullptr && *before == value)) {
                                continue;  // `tint` follows `iconTint` and `textColor`, which are reported
                            }
                            if (buttonLike && key == "color") {
                                plain.Set(colorKey, String(value));
                            } else if (buttonLike && key == "gradientColor") {
                                _report.AddOnce(kCssSource, 0, "the far end of a state gradient is derived from its start color, as the states of a <button> are: it is left out");
                            } else {
                                ReportStateChange(index, key);
                            }
                        }
                        if (!whole) {
                            continue;
                        }
                        // What the state takes away has no value among its attributes
                        for (const auto& [key, value] : plain.Entries()) {
                            const bool derived = key == "tint" || key == "blocksInput" || IsKeyOf(kPseudoColorKeys, key) ||
                                                 ((key == "gradientDirection" || key == "gradientColor") && (buttonLike || stateAttrs.Find("color") != nullptr));
                            if (derived || stateAttrs.Find(key) != nullptr) {
                                continue;
                            }
                            if (buttonLike && key == "color") {
                                _report.AddOnce(kCssSource, 0, "a state cannot have a transparent fill: it is left out");
                            } else {
                                ReportStateChange(index, key);
                            }
                        }
                    }
                }
            }

            /// A change that a state rule makes and no element shows
            void ReportStateChange(int index, const String& key) {
                const WebKind kind = _nodes[index].kind;
                const char* tag = _document.nodes[_nodes[index].html].tag.c_str();
                if (kind == WebKind::Toggle || kind == WebKind::Slider || kind == WebKind::Progress) {
                    _report.AddOnce(kCssSource, 0,
                                    Format("a state rule does not apply to a toggle, slider or progress bar: its states are derived from its colors ('{}' of a <{}> is left out)", key.c_str(), tag));
                } else {
                    _report.AddOnce(kCssSource, 0,
                                    Format("a state rule can change only the background of a <button> or an <input> (an <input> has no :checked), not '{}' of a <{}>", key.c_str(), tag));
                }
            }

            // ---- the output ----

            [[nodiscard]] String UniqueName(const String& tag) {
                // The names tried before are taken (an id of the document may be `div-7`), so counting goes on where the last call stopped: one call per element must not
                // start at 1 again
                int& suffix = _nextNameSuffix[tag];
                while (true) {
                    String candidate = Format("{}-{}", tag.c_str(), ++suffix);
                    if (_usedNames.insert(candidate).second) {
                        return candidate;
                    }
                }
            }

            /// A button with an icon and a text (a counter's number is one): the icon is left of the caption, in a child each
            [[nodiscard]] bool IsIconLeft(int index) const {
                const Attrs& attrs = _baseAttrs[index];
                const String* text = attrs.Find("text");
                return attrs.Find("icon") != nullptr && ((text != nullptr && !text->empty()) || attrs.Find("counterBind") != nullptr);
            }

            static void AddComponentAttribute(pugi::xml_node component, const Attrs& attrs, StringView key) {
                if (const String* value = attrs.Find(key)) {
                    component.append_attribute(String(key).c_str()) = value->c_str();
                }
            }

            static pugi::xml_node ComponentsOf(pugi::xml_node element) {
                const pugi::xml_node components = element.child("components");
                return components ? components : element.append_child("components");
            }

            /// The `UITransitionComponent` of an element, from the transition keys of its attributes; none when it has no duration
            static void AddTransitionComponent(pugi::xml_node element, const Attrs& attrs) {
                if (attrs.Find("duration") == nullptr) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = "UITransitionComponent";
                for (const StringView key : kTransitionKeys) {
                    AddComponentAttribute(component, attrs, key);
                }
            }

            /// The badge or the counter of an element; none when the attributes have no first key of @p keys
            template <size_t N>
            static void AddDataComponent(pugi::xml_node element, const Attrs& attrs, const char* type, const ComponentKey (&keys)[N]) {
                if (attrs.Find(keys[0].attribute) == nullptr) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = type;
                for (const ComponentKey& key : keys) {
                    if (const String* value = attrs.Find(key.attribute)) {
                        component.append_attribute(String(key.field).c_str()) = value->c_str();
                    }
                }
            }

            static void AddWindowButtonComponent(pugi::xml_node element, const Attrs& attrs) {
                if (std::none_of(std::begin(kWindowButtonKeys), std::end(kWindowButtonKeys), [&attrs](const ComponentKey& key) { return attrs.Find(key.attribute) != nullptr; })) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = "UIWindowButtonComponent";
                for (const ComponentKey& key : kWindowButtonKeys) {
                    if (const String* value = attrs.Find(key.attribute)) {
                        component.append_attribute(String(key.field).c_str()) = value->c_str();
                    }
                }
            }

            /// What goes on the element of a node itself, whatever it became
            static void AddElementComponents(pugi::xml_node element, const Attrs& attrs) {
                AddTransitionComponent(element, attrs);
                AddDataComponent(element, attrs, "UIBadgeComponent", kBadgeKeys);
                AddWindowButtonComponent(element, attrs);
                AddColumnComponent(element, attrs);
                AddDataComponent(element, attrs, "UIInputClicker", kRowClickerKeys);
                AddDataComponent(element, attrs, "UIStatesComponent", kStatesKeys);
            }

            static void AddColumnComponent(pugi::xml_node element, const Attrs& attrs) {
                if (attrs.Find(kColumnKey) == nullptr) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = "UITableColumnComponent";
                for (const ComponentKey& key : kColumnFields) {
                    if (const String* value = attrs.Find(key.attribute)) {
                        component.append_attribute(String(key.field).c_str()) = value->c_str();
                    }
                }
            }

            /// Goes where the `UITextComponent` is: on the element, or on the caption child
            static void AddCounterComponent(pugi::xml_node element, const Attrs& attrs) {
                AddDataComponent(element, attrs, "UICounterComponent", kCounterKeys);
            }

            /// The text of a control as a `UITextComponent`, with what a button or a toggle does by itself (@p defaults: a button centres its text, a toggle's caption centres it vertically and does
            /// not wrap);
            /// @p colorOnly writes the colour alone (the bar of a selected icon-only button takes it)
            template <size_t N>
            static void AddTextComponent(pugi::xml_node components, const Attrs& attrs, bool colorOnly, const ButtonTextDefault (&defaults)[N]) {
                if (colorOnly && attrs.Find("textColor") == nullptr) {
                    return;
                }
                pugi::xml_node component = components.append_child("component");
                component.append_attribute("type") = "UITextComponent";
                for (const StringView key : kTextComponentKeys) {
                    if (colorOnly && key != "textColor") {
                        continue;
                    }
                    if (attrs.Find(key) != nullptr) {
                        AddComponentAttribute(component, attrs, key);
                        continue;
                    }
                    const auto* centring = std::find_if(std::begin(defaults), std::end(defaults), [&](const ButtonTextDefault& entry) { return entry.key == key; });
                    if (!colorOnly && centring != std::end(defaults)) {
                        component.append_attribute(String(key).c_str()) = String(centring->value).c_str();
                    }
                }
            }

            static void AddTextComponent(pugi::xml_node components, const Attrs& attrs, bool colorOnly) {
                AddTextComponent(components, attrs, colorOnly, kButtonTextDefaults);
            }

            /// One child element that holds one component; its name is the button's with @p suffix, or none when the button has none
            pugi::xml_node AppendPartChild(pugi::xml_node children, const WebNode& node, StringView suffix) {
                pugi::xml_node element = children.append_child("element");
                element.append_attribute("type") = "UIElement";
                if (!node.name.empty()) {
                    element.append_attribute("name") = Format("{}{}", node.name.c_str(), String(suffix).c_str()).c_str();
                }
                ++_report.elements;
                return element;
            }

            /// A button as an element with the components of a button: the text, always a clicker, a tooltip, and for an icon one child (the image) or two (the image and the caption).
            /// `ui-controls.md` ("Components") has the forms; step 1 of the content migration (`Migrate/Steps/ButtonComposer.h`) writes the same ones
            void WriteButton(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];
                const bool hasIcon = attrs.Find("icon") != nullptr;
                const bool iconLeft = IsIconLeft(index);

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                bool ownStack = false;
                for (const auto& [key, value] : attrs.Entries()) {
                    const bool moved =
                        IsKeyOf(kTextComponentKeys, key) || IsKeyOf(kClickerKeys, key) || IsKeyOf(kIconKeys, key) || IsComponentKey(key) || key == "tooltip" || (iconLeft && key == "fontSize");
                    // The children of an icon button are a stack of their own, so its own stack attributes would fight them
                    const bool stack = hasIcon && IsKeyOf(kStackKeys, key);
                    ownStack |= stack;
                    if (!moved && !stack) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                if (ownStack) {
                    _report.AddOnce(kHtmlSource, _document.nodes[node.html].line,
                                    "a <button> with data-icon lays its icon and caption out itself: display: flex, gap, padding, flex-direction, flex-wrap and align-items on it are left out");
                }
                if (iconLeft) {
                    element.append_attribute("layout") = "Stack";
                    element.append_attribute("direction") = "Horizontal";
                    element.append_attribute("padding") = Format("{},0,0,0", UIImageComponent::kIconPadding).c_str();
                    element.append_attribute("spacing") = Number(UIImageComponent::kIconGap).c_str();
                    element.append_attribute("crossAlign") = "Center";
                }
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                if (!hasIcon) {
                    AddTextComponent(components, attrs, false);
                    AddCounterComponent(element, attrs);
                } else if (!iconLeft) {
                    AddTextComponent(components, attrs, true);
                }
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                for (const StringView key : kClickerKeys) {
                    AddComponentAttribute(clicker, attrs, key);
                }
                if (const String* tooltip = attrs.Find("tooltip")) {
                    pugi::xml_node component = components.append_child("component");
                    component.append_attribute("type") = "UITooltipComponent";
                    component.append_attribute("text") = tooltip->c_str();
                }
                AddElementComponents(element, attrs);
                if (!hasIcon) {
                    return;
                }

                const String* tint = attrs.Find("tint");
                pugi::xml_node children = element.append_child("children");
                pugi::xml_node icon = AppendPartChild(children, node, kIconSuffix);
                if (iconLeft) {
                    icon.append_attribute("height") = Percent(UIImageComponent::kIconWithTextShare).c_str();
                } else {
                    icon.append_attribute("anchor") = "Center";
                    const String side = Percent(UIImageComponent::kIconOnlyShare);
                    icon.append_attribute("width") = side.c_str();
                    icon.append_attribute("height") = side.c_str();
                }
                icon.append_attribute("aspectRatio") = "1";
                pugi::xml_node image = icon.append_child("components").append_child("component");
                image.append_attribute("type") = "UIImageComponent";
                image.append_attribute("sprite") = attrs.Find("icon")->c_str();
                if (tint != nullptr) {
                    image.append_attribute("tint") = tint->c_str();
                }
                if (iconLeft) {
                    pugi::xml_node caption = AppendPartChild(children, node, kCaptionSuffix);
                    caption.append_attribute("flex") = "1";
                    caption.append_attribute("height") = "100%";
                    if (const String* fontSize = attrs.Find("fontSize")) {
                        caption.append_attribute("fontSize") = fontSize->c_str();
                    }
                    AddTextComponent(caption.append_child("components"), attrs, false);
                    AddCounterComponent(caption, attrs);
                }
            }

            /// A toggle as a row: an element with a clicker (`disabled`) and the toggle component (`bind`, `action`, `onValue`, `offValue`), laid out as a horizontal stack of the caption and the
            /// switch, each a child. `ui-controls.md` ("Components") has the form; step 3 of the content migration (`Migrate/Steps/`) writes the same one
            void WriteToggle(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                bool ownStack = false;
                for (const auto& [key, value] : attrs.Entries()) {
                    const bool moved = IsKeyOf(kTextComponentKeys, key) || IsKeyOf(kToggleKeys, key) || IsKeyOf(kSwitchKeys, key) || IsComponentKey(key) || key == "disabled" || key == "fontSize";
                    const bool stack = IsKeyOf(kStackKeys, key);  // the row is a stack of its own
                    ownStack |= stack;
                    if (!moved && !stack) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                if (ownStack) {
                    _report.AddOnce(kHtmlSource, _document.nodes[node.html].line,
                                    "a toggle lays its caption and switch out itself: display: flex, gap, padding, flex-direction, flex-wrap and align-items on it are left out");
                }
                element.append_attribute("layout") = "Stack";
                element.append_attribute("direction") = "Horizontal";
                element.append_attribute("spacing") = Number(UISwitchComponent::kCaptionGap).c_str();
                element.append_attribute("crossAlign") = "Center";
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                AddComponentAttribute(clicker, attrs, "disabled");
                pugi::xml_node toggle = components.append_child("component");
                toggle.append_attribute("type") = "UIToggleComponent";
                for (const StringView key : kToggleKeys) {
                    AddComponentAttribute(toggle, attrs, key);
                }
                AddElementComponents(element, attrs);

                pugi::xml_node children = element.append_child("children");
                pugi::xml_node caption = AppendPartChild(children, node, kCaptionSuffix);
                caption.append_attribute("flex") = "1";
                caption.append_attribute("height") = "100%";
                if (const String* fontSize = attrs.Find("fontSize")) {
                    caption.append_attribute("fontSize") = fontSize->c_str();
                }
                pugi::xml_node captionComponents = caption.append_child("components");
                AddTextComponent(captionComponents, attrs, false, kToggleTextDefaults);
                captionComponents.last_child().append_attribute(kFadeWhenDisabledKey) = "true";
                AddCounterComponent(caption, attrs);
                pugi::xml_node track = AppendPartChild(children, node, kSwitchSuffix);
                track.append_attribute("height") = "100%";
                track.append_attribute("aspectRatio") = Number(UISwitchComponent::kAreaAspect).c_str();
                pugi::xml_node look = track.append_child("components").append_child("component");
                look.append_attribute("type") = "UISwitchComponent";
                for (const StringView key : kSwitchKeys) {
                    AddComponentAttribute(look, attrs, key);
                }
            }

            /// A slider as one element with a clicker that leaves its plate still (`disabled`) and the slider component. The same form as the step
            void WriteSlider(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                for (const auto& [key, value] : attrs.Entries()) {
                    if (!IsKeyOf(kSliderKeys, key) && !IsKeyOf(kSwitchKeys, key) && !IsComponentKey(key) && key != "disabled") {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                clicker.append_attribute("stateLook") = "false";
                AddComponentAttribute(clicker, attrs, "disabled");
                pugi::xml_node slider = components.append_child("component");
                slider.append_attribute("type") = "UISliderComponent";
                for (const StringView key : kSliderKeys) {
                    AddComponentAttribute(slider, attrs, key);
                }
                for (const StringView key : kSwitchKeys) {
                    AddComponentAttribute(slider, attrs, key);
                }
                AddElementComponents(element, attrs);
            }

            /// A text field as one element with a clicker (`disabled`, the states of the box) and the field component
            void WriteInput(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                for (const auto& [key, value] : attrs.Entries()) {
                    if (!IsKeyOf(kFieldKeys, key) && !IsComponentKey(key) && key != "disabled") {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                AddComponentAttribute(clicker, attrs, "disabled");
                pugi::xml_node field = components.append_child("component");
                field.append_attribute("type") = "UITextFieldComponent";
                for (const StringView key : kFieldKeys) {
                    AddComponentAttribute(field, attrs, key);
                }
                AddElementComponents(element, attrs);
            }

            /// A chart as a plain element with the chart component, its series the items of the component
            void WriteChart(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                for (const auto& [key, value] : attrs.Entries()) {
                    const bool series = StringView(key).substr(0, kSeriesColorKey.size()) == kSeriesColorKey;
                    if (!series && !IsKeyOf(kChartKeys, key) && !IsComponentKey(key)) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;

                pugi::xml_node chart = ComponentsOf(element).append_child("component");
                chart.append_attribute("type") = "UIChartComponent";
                for (const StringView key : kChartKeys) {
                    AddComponentAttribute(chart, attrs, key);
                }
                pugi::xml_node series = node.series.empty() ? pugi::xml_node() : chart.append_child("series");
                for (size_t i = 0; i < node.series.size(); ++i) {
                    const UIHtmlNode& html = _document.nodes[node.series[i]];
                    pugi::xml_node item = series.append_child("item");
                    item.append_attribute("data") = html.FindAttribute(kSeriesAttribute)->c_str();
                    if (const String* label = html.FindAttribute("data-label"); label != nullptr && !label->empty()) {
                        item.append_attribute("label") = label->c_str();
                    }
                    if (const String* color = attrs.Find(Format("{}{}", kSeriesColorKey, i + 1))) {
                        item.append_attribute("color") = color->c_str();
                    }
                    if (const String* text = html.FindAttribute("data-mode")) {
                        if (const auto mode = ModeOf(*text)) {
                            item.append_attribute("mode") = Format("{}", *mode).c_str();
                        }
                    }
                    if (const auto width = ReadSeriesWidth(html)) {
                        item.append_attribute("width") = Number(*width).c_str();
                    }
                }
                AddElementComponents(element, attrs);
            }

            void WriteNode(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                if (node.kind == WebKind::Chart) {
                    WriteChart(parent, index);
                    return;
                }
                if (node.kind == WebKind::Button) {
                    WriteButton(parent, index);
                    return;
                }
                if (node.kind == WebKind::Toggle) {
                    WriteToggle(parent, index);
                    return;
                }
                if (node.kind == WebKind::Slider) {
                    WriteSlider(parent, index);
                    return;
                }
                if (node.kind == WebKind::Input) {
                    WriteInput(parent, index);
                    return;
                }
                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(node.kind);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                const Attrs& attrs = _baseAttrs[index];
                const bool isText = node.kind == WebKind::Label;
                const bool isImage = node.kind == WebKind::Image;
                for (const auto& [key, value] : attrs.Entries()) {
                    if (!(isText && IsKeyOf(kTextComponentKeys, key)) && !(isImage && IsKeyOf(kImageKeys, key)) && !IsComponentKey(key)) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;
                if (isText || isImage) {
                    pugi::xml_node component = element.append_child("components").append_child("component");
                    component.append_attribute("type") = isText ? "UITextComponent" : "UIImageComponent";
                    if (isText) {
                        for (const StringView key : kTextComponentKeys) {
                            AddComponentAttribute(component, attrs, key);
                        }
                    } else {
                        for (const StringView key : kImageKeys) {
                            AddComponentAttribute(component, attrs, key);
                        }
                    }
                }
                AddCounterComponent(element, attrs);
                AddElementComponents(element, attrs);
                if (!node.children.empty()) {
                    pugi::xml_node children = element.append_child("children");
                    for (const int child : node.children) {
                        WriteNode(children, child);
                    }
                }
            }

            static void AppendSet(pugi::xml_node overrides, const String& element, const Vector<Pair<String, String>>& values) {
                if (values.empty()) {
                    return;
                }
                pugi::xml_node set = overrides.append_child("set");
                set.append_attribute("element") = element.c_str();
                for (const auto& [key, value] : values) {
                    set.append_attribute(key.c_str()) = value.c_str();
                }
            }

            /// @p when is the condition of the media block, to which the states of @p variant are added
            void WriteVariant(pugi::xml_node variants, UIVariantCondition when, const VariantOutput& variant) const {
                if (variant.states != nullptr) {
                    for (const String& name : variant.states->names) {
                        when.states.push_back(PoolString::Intern(StringView(name)));
                    }
                }
                pugi::xml_node node = variants.append_child("variant");
                const String text = when.ToText();
                if (!text.empty()) {
                    node.append_attribute("when") = text.c_str();
                }
                pugi::xml_node overrides = node.append_child("overrides");
                for (const Override& entry : variant.overrides) {
                    const String& element = _nodes[entry.node].name;
                    // The text of an icon-left button and of a toggle is the caption's, and the tint of a button is its icon's
                    const bool captionHolds = IsIconLeft(entry.node) || _nodes[entry.node].kind == WebKind::Toggle;
                    Vector<Pair<String, String>> own;
                    Vector<Pair<String, String>> caption;
                    Vector<Pair<String, String>> icon;
                    for (const auto& value : entry.values) {
                        const bool ofCaption = captionHolds && (value.first == "fontSize" || value.first == "textColor");
                        (ofCaption ? caption : value.first == "tint" ? icon : own).push_back(value);
                    }
                    AppendSet(overrides, element, own);
                    AppendSet(overrides, Format("{}{}", element.c_str(), String(kCaptionSuffix).c_str()), caption);
                    AppendSet(overrides, Format("{}{}", element.c_str(), String(kIconSuffix).c_str()), icon);
                }
            }

            [[nodiscard]] String Write(const Vector<VariantOutput>& variants) {
                // An element a variant names needs a name to be found by
                for (const VariantOutput& variant : variants) {
                    for (const Override& entry : variant.overrides) {
                        if (_nodes[entry.node].name.empty()) {
                            _nodes[entry.node].name = UniqueName(_document.nodes[_nodes[entry.node].html].tag);
                        }
                    }
                }

                pugi::xml_document document;
                pugi::xml_node ui = document.append_child("ui");
                pugi::xml_node elements = ui.append_child("elements");
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (_nodes[i].parent == -1) {
                        WriteNode(elements, static_cast<int>(i));
                    }
                }
                if (!variants.empty()) {
                    pugi::xml_node variantsNode = ui.append_child("variants");
                    for (const VariantOutput& variant : variants) {
                        if (variant.media == -1) {
                            WriteVariant(variantsNode, UIVariantCondition{}, variant);
                            continue;
                        }
                        for (const UIVariantCondition& alternative : _sheet.medias[variant.media].alternatives) {
                            WriteVariant(variantsNode, alternative, variant);
                        }
                    }
                }

                StringXmlWriter writer;
                document.save(writer, "  ", pugi::format_default | pugi::format_no_declaration);
                return writer.text;
            }

            const UIWebCompiler::StylesheetLoader& _loader;
            UIWebReport& _report;
            UIHtmlDocument _document;
            UICssSheet _sheet;
            Vector<Vector<UICssDeclaration>> _inlineStyles;
            Vector<WebNode> _nodes;
            Vector<Attrs> _baseAttrs;
            Vector<DeclarationList> _baseStyles;  ///< the styles outside every `@media` and state
            HashSet<String> _usedNames;
            HashMap<String, int> _nextNameSuffix;  ///< per tag, where UniqueName goes on counting
            UIWebStates _states;
            const Vector<String>* _onStates = nullptr;  ///< the states of the cascade running now
            bool _everyStateOn = false;                 ///< every declared state is on, whatever _onStates says
            Vector<String> _stateDurations;             ///< by node, the `stateDuration` the state rules give an element that had none
            HashSet<String> _changedByMedia;            ///< the changes no variant can write that were reported, `node key value`
            HashSet<String> _changedByStates;
            size_t _cascadeWork = 0;
        };

    }  // namespace

    String UIWebCompiler::Compile(StringView html, const StylesheetLoader& loadStylesheet, UIWebReport& report) {
        return Compiler(html, loadStylesheet, report).Run();
    }

}  // namespace BECore
