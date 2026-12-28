---
paths:
  - "src/Modules/BECore/UI/UIWeb*"
  - "src/Modules/BECore/UI/UIHtml*"
  - "src/Modules/BECore/UI/UICss*"
  - "tests/BECore/UIWeb*"
  - "**/*.ui.html"
  - "**/*.css"
---

# UI: screens in HTML and CSS

A source-to-source compiler: `UIWebCompiler::Compile(html, loadStylesheet, report)` turns HTML-like markup and CSS-like styles into the text of a `.ui.xml`; everything after that is the XML front-end (`src/Modules/BECore/UI/CLAUDE.md`). `UIWebDocumentLoader` takes `.ui.html` (`source="ui/menu.ui.html"` on a canvas), reads the `<link rel="stylesheet" href>` files beside it and logs what it left out with file and line. An `href` is relative to the HTML file and may climb with `..`: the joined path is folded before the lookup, so one that climbs above the first name of the document's path is not read, and an absolute one never names a real file. **A subset on purpose, not a browser:** whatever falls outside is an issue in `UIWebReport`, never silent.

Where a change goes, in `src/Modules/BECore/UI/`: a new property into `UIWebProperties`, a new attribute into `UIWebAttributes`, a new element or widget into `UIWebCompiler` (the tree and its checks) and, when it has an XML form of its own, `UIWebWriter`; what these share is in `UIWebTree.h`.

```html
<link rel="stylesheet" href="hud.css">
<div id="Hud" class="hud">
  <span id="Score">Score: {score}</span>
  <button id="Reset" data-action="GameReset">Reset</button>
</div>
```
```css
.hud   { anchor: top-left; left: 16px; top: 16px; width: 220px; height: 96px; background: #000000A0; }
#Reset { anchor: bottom-right; right: 12px; bottom: 10px; width: 96px; height: 48px; }
button:hover { background: #3a6; }
@media (orientation: portrait) { .hud { anchor: top; left: 0; width: 90%; } }
```

## Elements

`id` is the `name`; `class` is for selectors; `data-state` declares named states ("Named states"); `hidden` hides, whatever a `@media` or state rule says (a `display` or `visibility: visible` it adds is reported); `html` / `body` are transparent; `head`, `style`, `link`, `script`, `meta`, `title` are skipped.

| HTML | Becomes |
|------|---------|
| `button` | a composed `UIElement` (`ui-controls.md`, "Components"): `data-action` (or `action`), `data-value`, `disabled` are its `UIInputClicker`, the text its `UITextComponent`, `title` a `UITooltipComponent` (`{#key}` allowed). `data-icon` (a sprite name; an empty button is icon-only) is a child with a `UIImageComponent`: alone `<id>Icon` centred, with text `<id>Icon` and `<id>Caption` in a stack (the forms are in `ui-controls.md`); `data-icon-position="above"` is **reported and left is used** (no composed form yet). A button directly inside `data-widget="segmented"` is composed too (a segment). `data-icon`, `data-icon-position`, `title` on anything else are reported |
| container with `data-widget="segmented"` | `UISegmented`: `data-bind`, `disabled`, `<button data-value data-action>` children, composed like any button (the group finds them by the clicker). Needs `display: flex` (reported otherwise) |
| `data-widget="pages"` | `UIPages` (`ui-tabs-badges.md`): `data-bind`; each child is a page and its `id` is the value that shows it (a child without one is reported, and so is a missing `data-bind`) |
| `data-widget="toggle"` | the composed row (`ui-controls.md`, "Components"): text = the caption child, `data-bind`, `data-action`, `data-on` / `data-off` on `UIToggleComponent`, `disabled` on the clicker, the `-be-*` colours and shape on the switch child. A caption colour other than white also writes `trackColor` and `thumbColor` (the colour at 0.35 alpha, the colour), unless given |
| `data-widget="slider"` | one element with a clicker (`stateLook="false"`) and `UISliderComponent`: `data-bind`, `data-action`, `data-min` / `data-max` / `data-step` |
| `data-widget="progress"` | `UIProgressBar`: `data-bind`, `data-min`, `data-max`; never takes input |
| `data-widget="chart"` | an element with a `UIChartComponent` (`ui-charts.md`). Its children are the series, in order: `<div data-series="name">` with `data-label`, `data-mode="line\|points\|both"`, `data-width`, its own `background` the colour (none: the palette). Other children, text and a series' other `data-*`, hiding or gradient are reported. On the chart: `data-x-min` / `-x-max` / `-y-min` / `-y-max`, `data-x-title`, `data-y-title`, `data-legend`, `data-grid`, `data-readout`, `data-zoom="none\|x\|y\|both"`, `data-heatmap`, `data-value-min`, `data-value-max`; `data-bind` is reported. `pointer-events: none` writes `readout="false"` |
| `data-widget="list"` | `UIListView` (`ui-virtual-list.md`): `data-bind` (left out when a source is set from code); the one element inside is the item template (none, or more, is reported). `scrollAxis` is read from `overflow` as of a scroll view, else from the flex `direction`, crossed by `flex-wrap: wrap`: a list scrolls and cuts its content whatever `overflow` says. `flex-wrap: wrap` is the grid; `gap` and `padding` need `display: flex`, and `align-items` is reported. The tokens of an item are written as they stand: `{.x}` and `{$index}` in a text, `title` and `placeholder`; `.x` in `data-bind`, `data-badge` and `data-counter`; `$index` in `data-action` and `data-value`; `{.x}` as `data-icon` or `src` |
| `data-widget="tree"` | `UITreeView` (`ui-tree-view.md`, "In HTML"): `data-bind`, `data-select`, `data-select-action`, `data-multi`, `data-rename-action`, `data-indent`; one plain element inside, the row template (none, more, or a text or control of its own, is reported) |
| `data-widget="table"` | `UITable`: `data-bind`, `data-sort`, `data-sort-action`, `data-select`; two plain elements inside, the header row and the row template (`ui-table.md`, "In HTML") |
| `data-widget="windows"` | `UIWindowLayer` (`ui-windows.md`), stretched unless the style places or sizes it: each child is a window and its `id` opens it (a child without one is reported); `data-dim-time` (seconds) is `dimFade`, `data-preview` is `preview`, `-be-dim-color` is `dimColor` |
| `data-open="<window>"`, `data-close="<window>"` on a `button` or a plain element (group, panel, text, `img`) | also a `UIWindowButtonComponent`; on a widget, an `input` or a list it is reported. A group gets no `blocksInput` for it: the component takes the click itself |
| `img` | a `UIElement` with a `UIImageComponent`: `src` = its `sprite`, `object-fit: fill` = `stretch` |
| a container with `overflow: auto` / `scroll` | `UIScrollView` (`ui-scroll.md`): `display: flex` and the rest are its `layout`, as of any group. `background-image` is reported (a `<div>` around it takes it) |
| `input` (no `type`, or `type="text"`; another type is reported and read as text) | a `UIElement` with a `UIInputClicker` (`disabled`) and a `UITextFieldComponent` (`ui-text-field.md`): `data-bind`, `data-action` (or `action`), `placeholder`, `maxlength`, `data-filter="digits\|latin\|latin-digits"`, `data-allowed`. The text properties it reads are `color`, `font-size`, `font-family`, `font-weight`; alignment, shadow, outline and overflow are reported, and so is `value` (the value is the bound variable) |
| element with only text / inline elements (`span`, `p`, `h1`-`h6`, `label`, `b`, `br`...) | a `UIElement` with a `UITextComponent` (white space collapsed, `<br>` a line break); its `background` stays the element's `color` |
| any other with `background-image` | `UIPanel` |
| any other | `UIElement` (a group) |
| any of the above with `data-badge="<variables>"` | also a `UIBadgeComponent`; `data-badge-kind="dot\|count"` |
| a text element, `button` or toggle with `data-counter="<variable>"` | also a `UICounterComponent` where the `UITextComponent` is, so the number replaces the content; `data-counter-time` (seconds) is its `duration`. An empty `<div>` becomes a text element for it, and an icon button with no text gets a caption. Anywhere else it is reported |

A group takes clicks only with a visible `background` or `pointer-events: auto` (a full-screen wrapper must not swallow the app's clicks); `pointer-events: none` turns it off. A scroll view takes the pointer by itself, so only `pointer-events: none` writes `blocksInput="false"` on it. Text beside block elements is dropped and reported; an unknown tag is read as `div` and reported; every element needs its end tag. An element inside a text, a `button` or a toggle keeps its characters only: reported are a block element or `img` there, and an inline one with `id`, `hidden`, `title`, `data-*` or a style of its own that would change something. Reported too: text outside any element or directly in `<body>`, a `data-*` that nothing reads or that stands where nothing reads it, and a `<link>` that loads no sheet.

## Cascade and properties

Styles come from `<style>`, `<link rel="stylesheet" href>` and `style=""`, in the order of the document. CSS's cascade: `!important`, `style=""`, specificity, source order. Selectors: tag, `*`, `#id`, `.class`, compounds, lists, descendant and `>`, `:hover` / `:active` / `:disabled` / `:checked` on the last part. Inherited: `color`, `font-size`, `font-family`, `font-weight`, `text-shadow`, `-be-text-outline`, `text-align`, `line-height`, `white-space`. Shorthands and longhands are separate names: the later declaration wins by order. A declaration without a `:`, a property or a value is reported. A comment or `{` of a sheet that is never closed is reported and makes the report `broken` (in `style=""` the comment is only reported).

| CSS | Engine |
|-----|--------|
| `display: none`, `visibility: hidden` | `visible="false"` |
| `display: flex`, `flex-direction`, `gap`, `padding`, `flex-wrap`, `align-items`, `flex` / `flex-grow` | `layout="Stack"`, `direction`, `spacing`, `padding`, `wrapChildren`, `crossAlign`, `flex`. A basis of `flex` other than zero or `auto` is reported. No `justify-content` |
| `left` / `top` / `right` / `bottom` (px) | anchor `TopLeft` unless only right/bottom; all four or `inset` = `Stretch` with margins. Without `anchor`, each axis alone: both sides and no size stretch it (`anchorMin` / `anchorMax`, the sides are margins), both sides and a size keep left / top and report the other. With `anchor` the sides add up, and a pair with no size is reported |
| `anchor` (engine-only): `top-left` ... `stretch` | `anchor` (centering needs it) |
| `width`, `height`, `min-*`, `max-*`, `aspect-ratio`, `object-fit: cover` | lengths, `aspectRatio`, `aspectMode="Fill"` |
| `background`, `background-image: url(Name)`, `border-image-slice` | `color`, `sprite`, `sliceBorder`. Only a `UIPanel` draws the last two: on any other element they are reported, and so are `vertical-align`, `text-overflow` and the `-be-` text fit properties on an element with no text |
| `border-radius` (1 to 4 px values, CSS order) and the four `border-*-radius` | `cornerRadius` (`999px` is a pill; the builder clamps) |
| `border: <width> [solid\|none] <color>`, `border-width`, `border-color`, `border-style` | `borderWidth`, `borderColor` |
| `linear-gradient([dir,] c1, c2)` in `background` or `background-image` | `color` = c1, `gradientColor` = c2, `gradientDirection` |
| `box-shadow: x y [blur [spread]] color` (one or two layers), `none` | `shadow`; two layers: the first `glow`, the second `shadow` |
| `-be-highlight` (engine-only color), `-be-shape: square\|round` | `highlight`; `partShape` (toggle, slider, progress only) |
| `color`, `font-size`, `font-family` (a font path, else a family name, the first of a list), `font-weight`, `text-align`, `vertical-align`, `text-overflow`, `white-space`, `line-height` | `textColor`, `fontSize`, `font` or `fontFamily`, `fontWeight`, `align`, `verticalAlign`, `overflow`, `wrap`, `lineSpacing`. `font-weight`: `normal`, `bold` or 100..900 in steps of 100. A family name is not checked here (the table of `TextConfig.xml` is run-time data): an unknown one is the text's one warning at run time; generic names (`sans-serif`...) mean the default font |
| `text-shadow: <x> <y> [blur] <color>`, `-be-text-outline: <width> <color>` (`none` clears both) | `textShadow`, `textOutline`: a hard shadow and an outline, paint only. A blur and every shadow after the first are reported (drawn hard / left out). Like `color`, they reach only the elements that get a text component (a label, button or toggle) |
| `-be-text-fit: shrink`, `-be-min-font-size` | `overflow="AutoFit"`, `minFontSize` |
| `-be-track-color`, `-be-fill-color`, `-be-thumb-color` | of a toggle, slider, progress bar only; `-be-thumb-color` is also the `thumbColor` of the bar of a scroll view, list, tree or table |
| `overflow`, `overflow-x`, `overflow-y`: `auto` \| `scroll`; `visible` is the default | a container becomes a `UIScrollView`, `scrollAxis` from the `-x` / `-y` that scrolls. Where both do (plain `overflow`), the axis the content runs along: the flex `direction`, crossed by `flex-wrap: wrap` (rows that wrap scroll down), vertical without `display: flex`. Reported: two axes asked for by name, `hidden` with no scrolling on the other axis (only a scroll view cuts its content), and scrolling on anything that is not a container. A `@media` or state rule cannot start, stop or turn it |
| `-be-scroll-snap: none\|start\|center`, `-be-scroll-bar: auto\|always\|never` | `snap`, `scrollBar` of a scroll view, list or tree; a table has the bar only (reported on anything else) |
| `-be-axis-color`, `-be-grid-color`, `-be-low-color`, `-be-high-color`, `color` | `axisColor`, `gridColor`, `lowColor`, `highColor`, `textColor` of `data-widget="chart"` (the `-be-` four not inherited; reported on anything else) |
| `-be-badge-color` | `color` of the badge of `data-badge` (not inherited; reported without it) |
| `-be-dim-color` | `dimColor` of `data-widget="windows"` (not inherited; reported on anything else) |
| `-be-icon-color` | the `tint` of the icon of a button with `data-icon` (not inherited; reported on anything else and on a button without `data-icon`) |
| `caret-color`, `-be-placeholder-color`, `-be-selection-color`, `-be-focus-color` | `caretColor`, `placeholderColor`, `selectionColor`, `focusColor` of an `input` (not inherited; reported on anything else). The focus look is the field's own: `:focus` is not read |
| `opacity: <0..1 or %>` | `opacity` (paint only, the element and its subtree; out of range is reported) |
| `transition: <property> <time> [<easing>], ...`, `-be-transition-scale: <n>`, `-be-transition-slide: <x>px <y>px`, `-be-transition-input: allow\|block` | `opacity` makes a `UITransitionComponent` (fade) and `transform` its scale / slide (the end values are the two `-be-` properties; the page `ui-transitions.md`); the first time of those two entries in the source is `duration` (a `transform` with no end value does not count); `-be-transition-scale` is 0 or more; `allow` is `inputDuringTransition`. `background-color`, `color`, `border-color`, `all` are the `stateDuration` of the element (the state look eases; its curve is fixed, so an easing word there is not read). Easings: `linear`, `ease` and `ease-in-out` (`QuadInOut`), `ease-in`, `ease-out`; no word is `ease`. A delay, one `duration` for several entries, a second easing, a property or easing it cannot place (`width`, `cubic-bezier()`) are reported and the rest applies; `none` clears. `-be-transition-*` without the entry they belong to is reported |
| `:hover`, `:active`, `:disabled`, `:checked` with `background` | `hoverColor`, `pressedColor`, `disabledColor`, `selectedColor` of a button, a header cell of a table, a row template of a table with `data-action` and a row template of a tree, the first three of an `input`. Not on toggle / slider / progress (their states are derived; reported) |

**The box** (`.claude/rules/ui-shapes.md`): px only. A border is drawn inside the rect, so it is not layout (as with `box-sizing: border-box`); the same for shadows. The gradient takes two colors with no stop positions and the directions `to bottom|right|top|left` or `180|90|0|270deg` (`to top` and `to left` swap the colors); it replaces `background-color`, a `url()` beside it is the sprite drawn over it, and a `background` shorthand after it resets it. `box-shadow` has no `inset`, a colour is required, a third layer is reported. A box effect alone does not make a group take clicks, a visible gradient start does. The shifts of a button's states are automatic from its fill: a pseudo-class rule changes the background only (the far end of a gradient is derived from its start; one that changes another box property is reported), and so is one that takes something away (a transparent fill, `box-shadow: none`, `opacity: 1`).

Lengths px and %; colors `#rgb`, `#rrggbb`, `#rrggbbaa`, `rgb()`, `rgba()`, a few names.

**Theme tokens** (`UIThemes`, `ui-controls.md`): `var(--name)` is read wherever a colour is (`background`, `color`, `border`, `border-color`, the gradient stops, `box-shadow`, `text-shadow`, `-be-*` colours, the state rules) and written as `@name` in the attribute, so the compiled XML is the XML of the same screen with `color="@name"`. **The tokens are not defined in CSS:** they are the engine's table (`config/UIThemes.xml`), so a `--name: ...` declaration is reported like any unknown property, and so is a `var()` with a fallback (`var(--a, red)`), with a bad name, or in a property that is not a colour. A token counts as a visible fill (its theme colour is not known at compile time).

Reported, not understood: `em`, `rem`, `vw`, `vh`, `calc()`, `var()` other than the colour form above, `%` or `/` radii, `inset` shadows, per-side borders, a border style other than `solid` / `none`, `transform` (it is read only as an entry of `transition`), `animation`, `z-index`, `letter-spacing`, `font-weight: bolder` / `lighter` / `450`, `margin` on a non-filling element, `justify-content`, `grid`, attribute selectors, `+`, `~`, other pseudo-classes and elements, `@import`, `@font-face`, `@keyframes`.

## Limits

A file can be made as large, as deep and as odd as one likes, so the readers keep to limits far above any screen (the constants are in `UIHtmlParser.h`, `UICssParser.h`, `UIWebCompiler.h`, the states of one element in `UIStatesComponent.h`): a document or style sheet of 1 MiB, 8192 nodes (elements and pieces of text), 64 levels of nesting, 64 attributes of 16 KiB each, 1024 rules and 16384 declarations of one compile, all its sheets (a second linked sheet is cut early by the count of the first ones; 256 declarations in a block), 16 `@media` blocks of 8 queries, 16 sets of states asked together and 16 states of one element, a selector of 1024 bytes, 16 parts and a list of 32. Over a limit of the document, the sheet, the nesting or the node count: **one entry in the report** and the rest of that document or sheet is left out (what was read stays); an attribute, a block, a selector or a query over its own limit is left out alone with an entry. The matching of rules against elements has a total (`UIWebCompiler::kMaxCascadeWork`) of steps: one per element (the floor: its rules and inherited declarations), per selector tried and per compound checked, and a compound with classes also pays for the scan of the element's `class` attribute (`kClassScanUnit` bytes a step, per class); an element inherits at most one declaration per inherited property, the winning one of its parent that is understood, so what an ancestor matched is not copied down the tree; the look for an own style of an element inside a text pays for its matching and for the declarations of the rules that match. When it is spent the matcher stops at once, the report says so and the rest of the elements are styled by what they inherit and their `style=""`. A report keeps 200 entries (then one says that more follow), every message and source is cut and has no control character, and the text of the file a message repeats is cut first (`UIText::Excerpt`), so the reason at the end of a message stays. A number that is not finite (`nan`, `inf`) is no number in a colour, length, ratio or grow factor: the declaration is reported. A test of a limit lives beside the other compile tests (`UIWeb*Test.cpp`) and asserts the report; what the limits cost is the benchmark `ui-web-limits` of `.claude/rules/perf-project.md`.

## `@media`

`and`-joined `(feature: value)` terms (`orientation`, `min-`/`max-` `width` / `height` / `aspect-ratio`), commas for "or" → a `UIVariantCondition` in canvas units (after the scaler), not browser pixels. The cascade runs again per block and what differs becomes the variant's overrides: visibility, anchor, offset, size, direction, font size and the look (`ui-layout.md`, "Layout"; not the corner radii or the gradient's direction). Anything else in a block is reported. The edge anchors of a half-stretched axis are not among them: a rule that needs other ones keeps the element's anchor and offset as the base has them. An element a variant names without an `id` gets one (`div-1`). The font size and text color of a toggle and of a button with an icon and a text are the caption's, the tint of a button's icon the icon's: the `<set>` is written for `<id>Caption` / `<id>Icon`.

## Named states

`data-state="hinted:puzzle.hinted;warning"` declares the states of an element (`ui-states.md`): a name, with the `UIVars` variable that turns it on when it has one (it makes the `UIStatesComponent`; in a list's template `.field` is the item's). A class of a selector that some element declares as a state is that state: the cascade runs again with each set of states a selector asks for added as classes of the declaring elements, and what differs becomes a `state:` variant, within a `@media` block too where the two meet. It can change what a `@media` variant can, so the same is reported; `:hover` and the other pseudo-classes work inside such a rule. Where CSS decides by specificity between two states no selector joins, the variants are ordered by the strongest rule of each set, not per property. A state that changes `opacity` eases over the `opacity` time of `transition` when no color entry gave a `stateDuration`; show and hide keep the transition of the element's own rule. Reported too: a name both in `class` and `data-state`, a state declared on an element and on its ancestor (on at runtime for both), `data-state` on what makes no element.

## Checking

The compile is pure, so a test gives it strings. `tests/BECore/UIWebTest.cpp` compares the app menu, the choice panel and the settings panel (`tests/BECore/UIScreenFixtures.h`, one source with their screen tests) with their XML at five sizes and runs `ValidateOnMatrix`. When a screen does not look as written, read the report.
