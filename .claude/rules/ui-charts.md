---
paths:
  - "src/Modules/BECore/UI/UIChart*"
  - "tests/BECore/UIChart*"
---

# Charts

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`. Live line and point charts and a heat map: game code feeds named series and grids, a `UIChartComponent` on a plain `UIElement` draws the ones it names.

## Data to widget

The way round of `UIVars`: `CoreManager::GetUIChartData().Add("foxes"_intern, time, count)`; the chart reads at its draw, keeps no data and writes none, so several charts may show one series and nobody holds an element. The store (`UIChartData`) is runtime data: not saved, cleared when a Play ends, main thread only. A series and the number of series are bounded, `SetLimit` makes a rolling window, a refused point stores nothing and says why. A new point asks for a frame of a loop with frames on demand.

A script feeds the same store with `bagi.charts.add(name, x, y)`, `limit(name, n)` and `clear(name?)`. A name new to the pool is charged to the binding's budget of `bagi.vars`: `add` and `limit` intern it, so a limit set before the first point holds, while `clear` of an unknown name does nothing.

The store also holds grids of values for a heat map, under names apart from those of the series: `MakeGrid(name, columns, rows, area?)` makes or resizes one (another size unsets every cell, the same one keeps them), `SetCell` counts from 0 with row 0 at the bottom, and a cell never set is NaN. The area is the part of the data plane the grid covers, a unit per cell from the origin unless given. Grids, their sides and cells are bounded like the series. Scripts call `bagi.charts.grid(name, columns, rows, x0?, x1?, y0?, y1?)` and `cell(name, column, row, value)` with column and row from 1; `cell` of a grid nobody made is an error and interns nothing. `Clear(name)` empties the series and the grid of the name.

## The component

```xml
<component type="UIChartComponent" yMin="0" xTitle="Days" yTitle="Animals">
  <series>
    <item data="foxes" label="Foxes"/>
    <item data="rabbits" color="255,150,60,255" mode="Both" width="3"/>
  </series>
</component>
```

| Field | Meaning |
|-------|---------|
| `series` | drawn in this order. `data`: the name in the store; `label`: the legend's name (empty: `data`); `color` (transparent: a palette colour by position); `mode`: `Line`, `Points`, `Both`; `width` of the line, the marks follow it, 0 draws nothing |
| `xMin`, `xMax`, `yMin`, `yMax` | fixed ends of the axes, each on its own; an end that is not written follows the data |
| `xTitle`, `yTitle`, `legend` | the titles (the y one stands above its axis, not turned) and the row of names |
| `axes` | on unless written off. Off: no axis lines, grid, numbers or axis titles, whatever `grid` and the titles say, and the plot is the element but for the reach of the widest line or mark, the same on all sides, so the middle of an axis stays the middle of the element. `legend` (with the heat map's bar), `readout` and `zoom` stay their own: a bare line writes `legend="false"`, as the legend takes rows above the plot |
| `grid`, `axisColor`, `gridColor`, `textColor` | transparent colours are shades of white, made for a dark plate |
| `readout` | the value under the pointer ("The pointer"); on unless written off |
| `zoom` | `None`, `X`, `Y`, `Both`: the axes of "Zoom and pan". `None` unless written, so no chart takes the wheel unasked |
| `heatmap` | the name of a grid in the store, drawn under the series ("The heat map"); empty: none |
| `lowColor`, `highColor` | the two ends of the heat map's colours (transparent: a dark blue and a light yellow) |
| `valueMin`, `valueMax` | the values those colours stand for, each on its own; an end that is not written follows the cells that are set |

In HTML + CSS it is `<div data-widget="chart">` with a `<div data-series>` per series (`ui-web.md`, "Elements").

Every colour may be a theme token. Titles and labels may hold `{#key}` and `{var}`; numbers and data names are shown as they are. The font size is the element's `fontSize`; the box behind the chart is the element's own.

- A name with no series draws nothing; a series of one point has no line (`Points` shows it).
- **No room, no text.** The plot keeps a least size; the height goes to the numbers, then to the legend, then to the titles, and a number or a name that would lie on its neighbour is left out. A test reads what was placed with `ForEachText`.
- A field written by code or in the inspector shows at the next draw with no `Invalidate()`. A token written into a live colour needs `ResetTheme()` of the element, as everywhere.

`ui_tree` answers `chart` for the element (`ui-control-api.md`): the data and the ranges of the moment, not what was last drawn, and what the pointer reads (`ReadPointer`, which the drawing asks too).

## The heat map

The grid of `heatmap` lies on the same axes as the series: its area is a part of their data, so it sets the automatic ranges with them, and zoom and pan apply. It is drawn over the grid lines and under the axes and the series; an unset cell is not drawn, a value outside the scale takes the end colour, and a scale of one value gives one colour. Fixed ends the wrong way round are swapped.

- With `legend` a bar beside the plot shows the colours from low to high with the numbers of its ends; with no room it is left out like the other texts.
- The readout names the value of the cell under the pointer, the cell itself however small it is drawn, under the grid's name; over an unset cell there is none.
- `UIChartHeatmap` holds the cells, the scale and the finding; a test reads the rects with `GetHeatmap()`.

## The pointer

With `readout` the chart takes the pointer, so its element is hit-testable and a press on it does not reach what is below; off, the pointer goes through unless the element takes it by itself. A mouse over the plot, or a finger held on it, shows a mark on one point of each series and a plate with the pointer's x and each value, named as in the legend.

- A line is read at the point whose x is nearest to the pointer's, a `Points` series at the point nearest on screen. Only points inside the shown ranges are read; over the labels and the legend, or with no point, there is nothing.
- The chart keeps the pointer's place only (`UIChartReadout`), so the answer follows new data under a still pointer. It goes with the hover: another element, a scroll view that takes the drag, a hidden, disabled or covered screen, another list item.
- Numbers keep two digits more than the step of their axis. The plate stays in the element's rect: a narrow one cuts the names, a low one drops the last series, and with no room for a number only the marks are left.
- A test reads it with `GetReadout()`.

## Zoom and pan

With `zoom` the element is interactive. Over the plot the wheel zooms about the pointer (`dy`, inwards when positive) and pans x (`dx`, when x is named); elsewhere, and with `None`, the turn goes to what scrolls around the chart. A drag that begins on the plot pans once it went past the slop of the scroll views along a named axis, and the chart claims a gesture of those directions only, so a page still scrolls the other way.

- What was moved is `UIChartView`: runtime state of the component, not saved. An axis left alone follows the data; a moved one keeps its range while the data grow. It follows again after a zoom all the way out, a press on the reset mark (top right of the plot while something is moved), when `zoom` stops naming it, when no shown series has a point, or in another list item.
- A range is never narrower than `UIChartMath::IsUsable` nor than a small share of the whole data (`UIChartView::kMinSpanShare`: deeper, the float places of far points are too coarse to draw a line to them), and its centre stays inside the data.
- `ResolveRanges()` answers the shown range. A touch screen pans; it has no pinch.

## Reduction and cost

`UIChartMath` is pure. A line keeps of the consecutive points in one pixel column the first, lowest, highest and last, so peaks survive and a series whose x goes forward costs at most four corners a column whatever its length; a series whose x goes back and forth is not reduced that way. Marks are one per occupied pixel cell. A line is cut to the plot rect; its ink reaches half a width beyond it.

- A heat map is flat rects, not triangles, which the software renderer draws cheaply: a value takes one of `UIChartHeatmap::kLevels` colours and neighbours of one in a row are one rect, its edges on output pixels. Cells smaller than a pixel are merged into blocks that show the mean of their set cells, so the rects are bounded by the plot's pixels and the grid's cells; a build reads every set cell for the scale and those on the plot again. It builds again for a new value of a cell, and with `heatmap` any move of the view rebuilds it too.
- A draw compares what the geometry was made from (series and grid versions, rect, scale, fields, texts) and builds only when it moved, into buffers it keeps: a steady frame builds, lays out and allocates nothing. A frame with new points walks every point of the shown series for the ranges, and so does a turn of the wheel or a drag step.
- A frame that appends to a series at its limit allocates nothing either, once the axes have shown their longest and most numbers: a text never laid out before may grow its buffers once.
- The line is triangles with a one-pixel ramp on each side; a renderer that asks for `GeometryDetail::Reduced` (SDL software, where every triangle is dear, `ui-shapes.md`) gets the core alone, jagged.

## What is not there

Pinch zoom, more than one heat map or more than two colours of one, bars and pies, a time or a log axis, a turned y title, anti-aliasing of the marks.
