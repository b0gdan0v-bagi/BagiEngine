#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UIWebReport.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The web-style front-end of the UI: HTML-like markup and CSS-like styles in, the text of a `.ui.xml` document out.
     *
     * It builds nothing itself. The result is the XML the engine's own front-end reads, so the elements come from the same factories, the screen is laid
     * out, tested and drawn by the same code, and `UIDocument` / `UICanvasComponent` do not know which front-end wrote the file. What this class owns is the
     * translation:
     *
     * | HTML | Element |
     * |------|---------|
     * | `div`, `section`, `nav`, `ul`, `li`, ... | `UIPanel` when it has a `background-image`, else `UIElement` (a group) |
     * | `span`, `p`, `h1`..`h6`, `label`, or any element that holds only text | `UIElement` with a `UITextComponent` (its `background` is the element's `color`, the fill behind the text) |
     * | `button` | `UIElement` with `UITextComponent`, `UIInputClicker` and `UITooltipComponent` (`title`); also as a segment of a segmented group |
     * | `button` with `data-icon` | the same, the icon in a child `<N>Icon` (and `<N>Caption` with text); `-be-icon-color` is its `tint` (`ui-controls.md`) |
     * | `img` | `UIElement` with a `UIImageComponent` (`src` is the sprite name) |
     * | `input` | `UIElement` with `UIInputClicker` and `UITextFieldComponent` (`data-bind`, `data-action`, `placeholder`, `maxlength`, `data-filter`, `data-allowed`) |
     * | any element with `data-widget="segmented"` | `UISegmented` (`data-bind` is `bind`; its `<button data-value>` children are the segments, composed like any button) |
     * | any element with `data-widget="toggle"` | a row `UIElement` with a clicker and `UIToggleComponent`, children `<N>Caption` and `<N>Switch` (`ui-controls.md`) |
     * | any element with `data-widget="slider"` | `UIElement` with `UIInputClicker` (`stateLook="false"`) and `UISliderComponent` |
     * | any element with `data-widget="progress"` | `UIProgressBar` (`data-bind`, `data-min`, `data-max`) |
     * | any element with `data-widget="pages"` | `UIPages` (`data-bind`; each child is a page and its `id` is the value that shows it) |
     * | any element with `data-widget="list"` | `UIListView` (`ui-virtual-list.md`): `data-bind`; its one element child is the item template |
     * | any element with `data-widget="table"` | `UITable` (`ui-table.md`): `data-bind`, `data-sort`, `data-sort-action`, `data-select`; holds a header row and a row template |
     * | any element with `data-widget="tree"` | `UITreeView` (`ui-tree-view.md`, "In HTML"); its one plain element child is the row template |
     * | a header cell of a table | also a `UITableColumnComponent` (`data-sort-key`, `data-resizable="false"`) |
     * | the row template of a table with `data-action` | also a `UIInputClicker` (`data-value`; `$index` picks the row) |
     * | any element with `data-widget="chart"` | `UIElement` with a `UIChartComponent` (`ui-charts.md`); a `<div data-series>` child is a series, its `background` the colour |
     * | any element with `data-widget="windows"` | `UIWindowLayer` (`ui-windows.md`), stretched unless placed: each child is a window, by its `id`; `-be-dim-color`, `data-dim-time`, `data-preview` |
     * | `data-open`, `data-close` on a `button` or a plain element | a `UIWindowButtonComponent` |
     * | `data-badge` on any element | a `UIBadgeComponent` (`data-badge-kind="dot\|count"`, `-be-badge-color`) |
     * | `data-counter` on an element with a text, also an empty one | a `UICounterComponent` beside the `UITextComponent` (`data-counter-time` in seconds is its `duration`) |
     * | a container with `overflow: auto` or `scroll` | `UIScrollView` (`ui-scroll.md`); `-be-scroll-snap` is `snap`, `-be-scroll-bar` is `scrollBar` |
     * | `id` | `name` |
     *
     * Styles come from `<style>`, `<link rel="stylesheet" href>` (read through the loader function) and `style=""`, in the order of the document, and the cascade is the CSS one: specificity (ids,
     * classes, tags), then source order,
     * `!important` first and a `style=""` over a rule. `color`, `font-size`, `font-family`, `font-weight`, `text-shadow`, `-be-text-outline`, `text-align` and `line-height` are inherited. `@media`
     * blocks become responsive variants: for each block the cascade is run again with its rules and what changed becomes the overrides of the variant, so a variant can change only what
     * UIElementOverride can. The named states an element declares (`data-state="hinted:puzzle.hinted;warning"`, UIWebStates) work the same way: the cascade is run with each set of
     * them that a selector asks for added as classes, and what changed becomes a `state:` variant (and one per media block where the two meet). The engine-only `-be-track-color`, `-be-fill-color` and
     * `-be-thumb-color` set `trackColor`, `fillColor` and `thumbColor` of the three widgets (the last of a scroll view too), `-be-icon-color` the `tint` of the icon of a button (a toggle's
     * `trackColor` and `thumbColor` that the author left out are written from its text colour, as the migration step does, because the switch cannot see the caption); the states of the widgets are
     * derived, so a state rule on them is reported. `:hover`, `:active`, `:disabled` and `:checked` on a button, a header cell of a table, a row template of a table with an action or of a tree set
     * its four fills (`hoverColor`, `pressedColor`, `disabledColor`, `selectedColor`); an `input` takes the first three. `caret-color`, `-be-placeholder-color`, `-be-selection-color` and
     * `-be-focus-color` are the colors of its component.
     * `-be-axis-color`, `-be-grid-color`, `-be-low-color` and `-be-high-color` are those of a chart, and its `color` the `textColor`.
     *
     * The box (`UIBoxStyle`): `border-radius` and its longhands, `border` / `border-width` / `border-color` / `border-style` (a border is drawn inside the rect and is not layout), `linear-gradient()`
     * of two colors in `background` or `background-image` (a `url()` beside it is the sprite drawn over it), `box-shadow` of one layer (the shadow) or two (the first is the glow, the second the
     * shadow) and the engine-only `-be-highlight` and `-be-shape: round`
     * (`partShape` of a toggle, slider or progress bar). The shifts of a button's states follow its fill by themselves, so a pseudo-class rule changes the background only; a variant changes the box's
     * colors, border and shadows, not its radii.
     *
     * Everything outside the subset is an issue in the UIWebReport and is left out; the supported properties are listed in `.claude/rules/ui-web.md`.
     * The conversion is pure: no resource, window or renderer is touched, so it is tested with strings.
     *
     * **Limits.** The parsers keep the size of the input within bounds (`UIHtmlParser`, `UICssParser`); the cost of matching is a product of the two (elements, rules,
     * declarations, once for the base and again for every `@media` block and every state), so the cascades of one compile together may take `kMaxCascadeWork` steps. Past it
     * the matcher stops at once, the report says so and the rest of the elements are styled by what they inherit and their `style=""` only.
     */
    class UIWebCompiler {
    public:
        /// Steps of matching that all cascades of one compile may take together: one per element (plus its rules and inherited declarations), per selector tried and per compound
        /// checked, and the declarations that matched; the look for an own style of an element inside a text pays the same way. The largest screen of the engine takes a few
        /// thousand. The matcher stops at once when they are spent
        static constexpr size_t kMaxCascadeWork = 1'000'000;
        /// Bytes of a `class` attribute scanned for one step: a compound with classes pays for a scan of the whole attribute per class (a miss reads all of it)
        static constexpr size_t kClassScanUnit = 16;
        /// Sets of named states (`data-state`) the style sheets of one compile may ask for: each is another cascade, and one more per media block
        static constexpr size_t kMaxStateSets = 16;

        /// Gives the text of the style sheet at @p href (relative to the document), or nothing when it cannot be read
        using StylesheetLoader = MoveOnlyFunction<Optional<String>(StringView href)>;

        /// @p loadStylesheet may be empty when the document has no `<link>`
        [[nodiscard]] static String Compile(StringView html, const StylesheetLoader& loadStylesheet, UIWebReport& report);
    };

}  // namespace BECore
