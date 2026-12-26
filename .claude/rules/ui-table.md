---
paths:
  - "src/Modules/BECore/UI/UITable*"
  - "tests/BECore/UITable*"
---

# The table

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`; the rows are a virtual list (`ui-virtual-list.md`), the table itself a scroll view (`ui-scroll.md`).

`UITable` is a header row over virtual rows, the cells of both standing in the same columns. It is a class: it lays out what no `layout` can.

```xml
<element type="UITable" name="Scores" bind="scores" height="100%" spacing="4">
  <children>
    <element type="UIElement" name="Header" height="48" spacing="1">
      <children>
        <element type="UIElement" name="name" flex="1" minWidth="160"><components><component type="UITextComponent" text="Name"/></components></element>
        <element type="UIElement" name="score" width="120"><components><component type="UITextComponent" text="Score"/></components></element>
      </children>
    </element>
    <element type="UIElement" height="48">
      <children>
        <element type="UIElement" name="Name"><components><component type="UITextComponent" text="{.name}"/></components></element>
        <element type="UIElement" name="Score"><components><component type="UITextComponent" text="{.score}"/></components></element>
      </children>
    </element>
  </children>
</element>
```

## The parts

- **`children[0]` is the header row** (one child per column), **`children[1]` the row template** (one child per column too). Both are authored, saved and edited like any element; further children are ignored. Any element goes into a cell.
- **`GetShownChildren()` is the header row and a body the table makes**, so a walk of the screen (`ui-virtual-list.md`) sees those two and a walk of what was authored sees header and template. The body is a `UIListView` whose item template is `children[1]`: rows are its items. It is never saved, and the editor's pick stays out of it.
- The rows come as a list's do: a `UIListSource` given to the table (`SetSource`), or the variables of `bind` and their tokens.
- A table with fewer than two children, or a row template with another number of cells than the header, is reported once and shows what it can.

## Columns

- **Column `k` is header cell `k`.** Its id is the cell's `name`; its width the cell's `width` (units or a percent of the table), `flex`, `minWidth` and `maxWidth`, laid out as a horizontal stack over the table's width (`ui-layout.md`, "Layout"). A cell with neither `width` nor `flex` is a fill column (`flex` 1), and no column is narrower than its `minWidth`, else `UITable::kMinColumnWidth`.
- **A column whose header cell is not visible** (a variant, `SetElementVisible`) takes no room, and its cells in the rows are not visible either.
- The gap between columns is the header row's `spacing`; the gap between rows, the header included, the table's `spacing`.
- **The table places the direct children of the header row and of each row**, whatever their `layout`: a cell gets its column's place and width and the row's height. Inside a cell layout works as everywhere. `padding` of the table, the header row and the row template moves no column.
- The header row's height is its own `height`, a row's that of the template; the width of both is the table's, or that of the columns where they are wider.

## In HTML

```html
<div data-widget="table" data-bind="scores" data-sort="scoreSort" data-sort-action="SortScores" data-select="scoreRow">
  <div class="row"><span id="name" data-sort-key="name">Name</span><span id="score">Score</span></div>
  <div id="Row" class="row" data-action="PickScore" data-value="$index"><span>{.name}</span><span>{.score}</span></div>
</div>
```
```css
.row { display: flex; gap: 1px; height: 48px }
#score { width: 120px }
```

- **Every header cell gets a `UITableColumnComponent`**, so it is resizable unless it says `data-resizable="false"`; `data-sort-key` is its `sortKey`.
- **`data-action` and `data-value` on the row template** are its clicker; give the template an `id` too, or `ui_click` cannot name a row.
- `gap` of the table is between rows, of the header row between columns (as with any `gap`, under `display: flex`; one rule for both rows is the usual way). `width`, `flex`, `min-width`, `max-width` are read on header cells, `height` on the two rows.
- A table scrolls by itself: `overflow` is not read. What it cannot follow (the stack's placement of cells, a column size only a row cell has in its base style) is reported (`ui-web.md`); a `@media` rule that changes only a row cell's size, and `left` / `top` on a cell, are dropped without a report.

## Sort and selection

The table holds neither: **it asks and shows, the app sorts and writes the variable** (`UI/CLAUDE.md`, widgets own no app state).

- A header cell with `<component type="UITableColumnComponent" sortKey="score"/>` and a table with `sortAction`: a click emits `ActionEvent(sortAction, "score")`, or `"-score"` when the variable `sortBind` already says `score`. The app (or through it its `UIListSource`, whose version then moves) sorts and sets the variable.
- The header cell whose key the variable names, `-` or not, is `selected` and draws a triangle at its right, up for ascending; leave room for it beside a right-aligned caption.
- The row whose index equals the variable `selectionBind` is `selected`, also for a table that has a source and no `bind`. A click selects nothing by itself: give the row template a `UIInputClicker` with `value="$index"` and set the variable when its action comes. A button in a cell takes its own click, not the row's. With no `selectionBind` the table leaves `selected` of the rows alone.
- The draw writes both marks (`UITable::SyncState`), so a variable set by code shows at the next frame with no `Invalidate()`.

## Resize

- A press at the right edge of a header cell with `UITableColumnComponent` (`resizable` unless it says `false`; the strip is `UITableColumnComponent::kResizeStripWidth`, at most `kResizeStripShare` of the cell) and a drag set the width of the column, live. The release sorts nothing, and neither does a click on the strip. A sideways drag anywhere else on the header scrolls the table.
- The new width stands in for the cell's `width` and `flex`; `minWidth`, `maxWidth` and `kMinColumnWidth` still hold, and fill columns share what is left.
- It is **runtime state**, like a scroll offset: it survives scrolling and relayout, is not saved, emits no action and is lost when the screen file is reloaded. C++ uses `UITable::SetColumnWidth` / `GetColumnWidth` / `ResetColumnWidth` by the header cell's `name`; a cell without the component has no width to set.
- No `Invalidate()`: the table notices at the canvas's next look at its layout and places its own parts, with no layout of the canvas; one runs only when the rows' count or source moved by the same look.

## Scrolling

- **Two views, one in the other.** The table is a horizontal view over the header row and the body, the body a vertical view over the rows. So a sideways drag, wheel or thumb moves header and rows together, a vertical one the rows alone, and the header stays on top with nothing that pins it (`ui-scroll.md`, "Pointer and wheel", picks the view). A vertical wheel turns the columns where no rows can take it: on the header, which only the table holds, and over rows that all fit.
- The content across is the columns. `ScrollToItem` brings a row up; `GetOffset` and `ScrollTo` of the table are the sideways ones.
- `scrollAxis` and `snap` of a table are not read; `scrollBar` and `thumbColor` are those of both bars. The bar of the rows sits at the edge the table shows, not at the end of the columns.
- The validator sees a table as views: a cell is checked across its nearest one (`ui-layout.md`, `OutsideScrollView`), not against the canvas.
