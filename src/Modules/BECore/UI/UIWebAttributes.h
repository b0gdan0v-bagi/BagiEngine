#pragma once

#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UIWebProperties.h>
#include <BECore/UI/UIWebReport.h>
#include <BECore/UI/UIWebTree.h>

/// The attributes an element of each kind gets from its markup and its resolved style, and the readers of the values of the `data-*` attributes
namespace BECore::UIWebDetail {

    /// The declaration in effect among those of @p properties: the last one of @p declarations that is understood, null without one. An empty name is no property
    [[nodiscard]] const UICssDeclaration* WinnerOf(const DeclarationList& declarations, std::initializer_list<StringView> properties);

    /// Where a declaration was read, as an issue names it
    [[nodiscard]] StringView SourceOf(const UICssSheet& sheet, const UICssDeclaration& declaration);

    /// Reports what the declarations of one element say and the element does not do: at the place of the declaration, once per place
    class CssNotes {
    public:
        /// A null @p report says nothing
        CssNotes(UIWebReport* report, const UICssSheet& sheet, const DeclarationList& declarations, StringView tag) : _report(report), _sheet(sheet), _declarations(declarations), _tag(tag) {}

        /// Names the winner among @p properties, the names that set one value; without one nothing is added
        void Add(std::initializer_list<StringView> properties, StringView reason) const;

        /// Add() for each of @p properties, which set values of their own: each offends at its own place. An empty name is no property
        void AddEach(std::initializer_list<StringView> properties, StringView reason) const;

    private:
        UIWebReport* _report;
        const UICssSheet& _sheet;
        const DeclarationList& _declarations;
        StringView _tag;
    };

    struct ChartAttribute {
        const char* attribute;
        const char* field;
    };
    constexpr ChartAttribute kChartNumbers[] = {{"data-x-min", "xMin"}, {"data-x-max", "xMax"},         {"data-y-min", "yMin"},
                                                {"data-y-max", "yMax"}, {"data-value-min", "valueMin"}, {"data-value-max", "valueMax"}};
    constexpr ChartAttribute kChartSwitches[] = {{"data-axes", "axes"}, {"data-grid", "grid"}, {"data-legend", "legend"}, {"data-readout", "readout"}};
    constexpr ChartAttribute kChartTexts[] = {{"data-x-title", "xTitle"}, {"data-y-title", "yTitle"}, {"data-heatmap", "heatmap"}};
    constexpr const char* kChartZoomAttribute = "data-zoom";

    /// A number in an attribute: nothing when there is no attribute or it is not a number that is at least @p minimum
    [[nodiscard]] Optional<float> ReadNumber(const UIHtmlNode& html, StringView attribute, float minimum = -FLT_MAX);

    /// A number that keeps the precision of a double (a time, a large count), as the ends of a chart's axes are
    [[nodiscard]] Optional<double> ReadDouble(const UIHtmlNode& html, StringView attribute);

    /// The `data-width` of a series, within what a chart draws
    [[nodiscard]] Optional<float> ReadSeriesWidth(const UIHtmlNode& html);

    [[nodiscard]] Optional<UIChartZoom> ZoomOf(const String& name);

    [[nodiscard]] Optional<UIChartMode> ModeOf(const String& name);

    [[nodiscard]] Optional<float> ReadMaxLength(const UIHtmlNode& html);

    [[nodiscard]] Optional<UITextFilter> FilterOf(const String& name);

    [[nodiscard]] Optional<UIBadgeKind> BadgeKindOf(const String& kind);

    /// `opacity` and `transition`: the opacity and the state duration of the element, and the fields of the `UITransitionComponent` the writers make of the transition keys
    void AddTransition(Attrs& attrs, const Resolved& r, const CssNotes& notes);

    void AddBadge(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, const CssNotes& notes);

    /// On a kind that may not have it the attribute was reported when the node was added
    void AddWindowButton(Attrs& attrs, const UIHtmlNode& html, WebKind kind);

    void AddCounter(Attrs& attrs, const UIHtmlNode& html);

    void AddBind(Attrs& attrs, const UIHtmlNode& html);

    /// A list places its items itself: of the stack of `display: flex` only `spacing`, `padding` and `wrapChildren` (a grid) are its own
    void DropListStack(Attrs& attrs, const CssNotes& notes);

    /// The fields of a tree. `color` is what CSS paints a disclosure marker with; the rows are one column, so of the stack of `display: flex` only `spacing` and `padding` are its own
    void AddTree(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, const CssNotes& notes);

    void AddAttribute(Attrs& attrs, const UIHtmlNode& html, StringView attribute, StringView key);

    /// A table and its two rows place their direct children themselves: of the stack of `display: flex` only `spacing` stays (the table's between rows, the header row's between columns)
    void DropTableStack(Attrs& attrs, const CssNotes& notes);

    /// `data-action` and `data-value` of a row template: what picks a row (`value="$index"`)
    void AddRowClicker(Attrs& attrs, const UIHtmlNode& html);

    /// `data-action`, or `action` as on a button
    void AddAction(Attrs& attrs, const UIHtmlNode& html);

    void AddDisabled(Attrs& attrs, const UIHtmlNode& html);

    /// A number attribute written as a number (`1.0` and `1` both give `1`); one that is not a number (or is below @p minimum) is left out and was reported when the node was added
    void AddNumber(Attrs& attrs, const UIHtmlNode& html, StringView attribute, StringView key, float minimum = -FLT_MAX);

    /// The box attributes: corners, border, gradient, shadow, glow, highlight and the shape of the parts; each only when set
    void AddBox(Attrs& attrs, const Resolved& r, WebKind kind, const CssNotes& notes);

    /// The engine-only colors of the parts of the widgets and of the thumb of a scroll view; on any other element they are reported
    void AddWidgetColors(Attrs& attrs, const Resolved& r, WebKind kind, const CssNotes& notes);

    /// The off track and the thumb of a toggle followed the colour of its own text; the switch is a child that cannot see the caption, so the colours are written when the text
    /// is not white (step 3 of the content migration does the same). A colour the author gave stays; a theme token cannot be given an alpha, so it is the thumb only
    void AddDerivedSwitchColors(Attrs& attrs, const Resolved& r, const CssNotes& notes);

    /// The four colors a text field alone has; on any other element they are reported
    void AddFieldColors(Attrs& attrs, const Resolved& r, WebKind kind, const CssNotes& notes);

    /// The colors of a chart: of the parts it alone has (reported anywhere else) and its text, which is the CSS `color`
    void AddChartColors(Attrs& attrs, const Resolved& r, WebKind kind, const CssNotes& notes);

    /// The fields of the chart component that the `data-*` attributes and `pointer-events` give; a value that is not understood was reported when the node was added
    void AddChart(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, const CssNotes& notes);

    /// What the component of an `<input>` takes from the markup and the text properties; what a line under edit cannot show is reported
    void AddField(Attrs& attrs, const Resolved& r, const UIHtmlNode& html, const CssNotes& notes);

    void AddSprite(Attrs& attrs, const Resolved& r, StringView key);

    void AddPosition(Attrs& attrs, const Resolved& r, const CssNotes& notes);

    void AddSize(Attrs& attrs, const Resolved& r, WebKind kind);

    void AddImageFit(Attrs& attrs, const Resolved& r, const CssNotes& notes);

    /// The axis `overflow` makes an element scroll along; nothing when neither axis says `auto` or `scroll`. A view has one axis, so where both are asked for it is the one the content
    /// runs along
    [[nodiscard]] Optional<UIScrollAxis> ScrollAxisOf(const Resolved& r);

    /// `overflow` and the `-be-scroll-*` properties. `scrollAxis` is set whatever the element became, so that a `@media` or a state rule that starts or stops the scrolling shows in the
    /// difference of the attributes and is reported; `Run` drops it from everything but a scroll view and a list before the output is written
    void AddScroll(Attrs& attrs, const Resolved& r, WebKind kind, const String& tag, const CssNotes& notes);

    void AddStack(Attrs& attrs, const Resolved& r, const CssNotes& notes);

    void AddText(Attrs& attrs, const Resolved& r, const WebNode& node, const UIHtmlNode& html, const CssNotes& notes);

}  // namespace BECore::UIWebDetail
