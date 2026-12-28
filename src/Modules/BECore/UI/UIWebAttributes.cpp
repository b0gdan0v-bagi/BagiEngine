#include "UIWebAttributes.h"

#include <BECore/UI/UIColor.h>
#include <BECore/UI/UISwitchComponent.h>
#include <BECore/UI/UITextPainter.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIWebText.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore::UIWebDetail {

    namespace {

        struct FilterName {
            StringView name;
            UITextFilter filter;
        };
        constexpr FilterName kFilterNames[] = {{"digits", UITextFilter::Digits}, {"latin", UITextFilter::Latin}, {"latin-digits", UITextFilter::LatinDigits}};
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

        /// The axis the content runs along: the direction of the flex row or column, crossed when it wraps, and downwards without `display: flex`
        [[nodiscard]] UIScrollAxis ContentAxisOf(const Resolved& r) {
            const bool sideways = r.flex && (r.flexDirection != "Vertical") != r.wrapChildren.value_or(false);
            return sideways ? UIScrollAxis::Horizontal : UIScrollAxis::Vertical;
        }

        void AddFont(Attrs& attrs, const Resolved& r) {
            if (!r.fontPath.empty()) {
                attrs.Set("font", r.fontPath);
            } else if (!r.fontFamily.empty()) {
                attrs.Set("fontFamily", r.fontFamily);
            }
            if (r.fontWeight && *r.fontWeight != kFontWeightNormal) {
                attrs.Set("fontWeight", Number(static_cast<float>(*r.fontWeight)));
            }
        }

        /// A table scrolls its columns and its rows by itself, so `overflow` says nothing to it; of the `-be-scroll-*` properties it has the bar
        void AddTableScroll(Attrs& attrs, const Resolved& r, UIWebReport* report) {
            if (r.scrollSnap) {
                Note(report, "-be-scroll-snap does not apply to data-widget=\"table\": it does not snap");
            }
            if (r.scrollBar && *r.scrollBar != UIScrollBarMode::Auto) {
                attrs.Set("scrollBar", Format("{}", *r.scrollBar));
            }
        }

        /// The icon, its placement and its colour, and the tooltip of a button; each only when set (a bad placement was reported when the node was added; a colour without an icon is reported
        /// here). A button has no placement: its icon is always left of the caption
        void AddIcon(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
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

    }  // namespace

    Optional<float> ReadNumber(const UIHtmlNode& html, StringView attribute, float minimum) {
        const String* text = html.FindAttribute(attribute);
        if (text == nullptr) {
            return std::nullopt;
        }
        const auto number = UIText::ParseFiniteFloat(*text);
        return number && *number >= minimum ? number : std::nullopt;
    }

    Optional<double> ReadDouble(const UIHtmlNode& html, StringView attribute) {
        const String* text = html.FindAttribute(attribute);
        return text == nullptr ? std::nullopt : UIText::ParseFiniteDouble(*text);
    }

    Optional<UIChartZoom> ZoomOf(const String& name) {
        const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(name));
        for (const ZoomName& entry : kZoomNames) {
            if (lower == entry.name) {
                return entry.zoom;
            }
        }
        return std::nullopt;
    }

    Optional<float> ReadSeriesWidth(const UIHtmlNode& html) {
        const auto width = ReadNumber(html, "data-width", 0.0f);
        return width && *width <= UIChartComponent::kMaxWidth ? width : std::nullopt;
    }

    Optional<UIChartMode> ModeOf(const String& name) {
        const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(name));
        for (const ModeName& entry : kModeNames) {
            if (lower == entry.name) {
                return entry.mode;
            }
        }
        return std::nullopt;
    }

    Optional<float> ReadMaxLength(const UIHtmlNode& html) {
        const auto number = ReadNumber(html, "maxlength", 1.0f);
        if (!number || *number > static_cast<float>(UITextEdit::kMaxBytes) || std::floor(*number) != *number) {
            return std::nullopt;
        }
        return number;
    }

    Optional<UITextFilter> FilterOf(const String& name) {
        const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(name));
        for (const FilterName& entry : kFilterNames) {
            if (lower == entry.name) {
                return entry.filter;
            }
        }
        return std::nullopt;
    }

    Optional<UIBadgeKind> BadgeKindOf(const String& kind) {
        const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(kind));
        if (lower == "dot") {
            return UIBadgeKind::Dot;
        }
        if (lower == "count") {
            return UIBadgeKind::Count;
        }
        return std::nullopt;
    }

    void AddTransition(Attrs& attrs, const Resolved& r, UIWebReport* report) {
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

    void AddBadge(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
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

    void AddWindowButton(Attrs& attrs, const UIHtmlNode& html, WebKind kind) {
        if (kind != WebKind::Button && kind != WebKind::Group && kind != WebKind::Panel && kind != WebKind::Label && kind != WebKind::Image) {
            return;
        }
        for (size_t i = 0; i < std::size(kWindowButtonAttributes); ++i) {
            if (const String* window = html.FindAttribute(kWindowButtonAttributes[i]); window != nullptr && !window->empty()) {
                attrs.Set(kWindowButtonKeys[i].attribute, *window);
            }
        }
    }

    void AddCounter(Attrs& attrs, const UIHtmlNode& html) {
        if (const String* bind = html.FindAttribute("data-counter"); bind != nullptr && !bind->empty()) {
            attrs.Set("counterBind", *bind);
            AddNumber(attrs, html, "data-counter-time", "counterDuration", 0.0f);
        }
    }

    void AddBind(Attrs& attrs, const UIHtmlNode& html) {
        if (const String* bind = html.FindAttribute("data-bind")) {
            attrs.Set("bind", *bind);
        }
    }

    void DropListStack(Attrs& attrs, UIWebReport* report) {
        if (const String* align = attrs.Find("crossAlign"); align != nullptr && *align != "Stretch") {
            Note(report, "align-items does not apply to data-widget=\"list\": its items start at the padding, and one with no size across fills the view");
        }
        for (const StringView key : {"layout", "direction", "crossAlign"}) {
            attrs.Remove(key);
        }
    }

    void AddTree(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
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

    void AddAttribute(Attrs& attrs, const UIHtmlNode& html, StringView attribute, StringView key) {
        if (const String* text = html.FindAttribute(attribute)) {
            attrs.Set(key, *text);
        }
    }

    void DropTableStack(Attrs& attrs, UIWebReport* report) {
        const String* align = attrs.Find("crossAlign");
        if ((align != nullptr && *align != "Stretch") || attrs.Find("padding") != nullptr || attrs.Find("wrapChildren") != nullptr) {
            Note(report, "align-items, padding and flex-wrap do not apply to data-widget=\"table\", its header row or its row template: the table places their elements in its columns");
        }
        for (const StringView key : {"layout", "direction", "crossAlign", "padding", "wrapChildren"}) {
            attrs.Remove(key);
        }
    }

    void AddRowClicker(Attrs& attrs, const UIHtmlNode& html) {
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

    void AddAction(Attrs& attrs, const UIHtmlNode& html) {
        const String* action = html.FindAttribute("data-action");
        if (action == nullptr) {
            action = html.FindAttribute("action");
        }
        if (action != nullptr) {
            attrs.Set("action", *action);
        }
    }

    void AddDisabled(Attrs& attrs, const UIHtmlNode& html) {
        if (html.HasAttribute("disabled")) {
            attrs.Set("disabled", "true");
        }
    }

    void AddNumber(Attrs& attrs, const UIHtmlNode& html, StringView attribute, StringView key, float minimum) {
        if (const auto number = ReadNumber(html, attribute, minimum)) {
            attrs.Set(key, Number(*number));
        }
    }

    void AddBox(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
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

    void AddWidgetColors(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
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

    void AddDerivedSwitchColors(Attrs& attrs, const Resolved& r, UIWebReport* report) {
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

    void AddFieldColors(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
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

    void AddChartColors(Attrs& attrs, const Resolved& r, WebKind kind, UIWebReport* report) {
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

    void AddChart(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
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

    void AddField(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, UIWebReport* report) {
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

    void AddSprite(Attrs& attrs, const Resolved& r, StringView key) {
        if (!r.sprite.empty()) {
            attrs.Set(key, r.sprite);
        }
    }

    void Note(UIWebReport* report, String message) {
        if (report != nullptr) {
            report->AddOnce(kCssSource, 0, std::move(message));
        }
    }

    void AddPosition(Attrs& attrs, const Resolved& r, UIWebReport* report) {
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

    void AddSize(Attrs& attrs, const Resolved& r, WebKind kind) {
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

    void AddImageFit(Attrs& attrs, const Resolved& r, UIWebReport* report) {
        if (r.objectFit == "fill") {
            attrs.Set("stretch", "true");
        } else if (r.objectFit == "cover") {
            Note(report, "object-fit: cover is not supported on an <img>: it keeps its proportions inside the box (contain) or fills it (fill)");
        }
    }

    Optional<UIScrollAxis> ScrollAxisOf(const Resolved& r) {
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

    void AddScroll(Attrs& attrs, const Resolved& r, WebKind kind, const String& tag, UIWebReport* report) {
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

    void AddStack(Attrs& attrs, const Resolved& r, UIWebReport* report) {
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

    void AddText(Attrs& attrs, const Resolved& r, const WebNode& node, const UIHtmlNode& html, UIWebReport* report) {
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

}  // namespace BECore::UIWebDetail
