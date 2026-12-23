---
paths:
  - "src/Modules/BECore/UI/UIChart*"
  - "tests/BECore/UIChart*"
---

# Charts

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`. Live line and point charts: game code feeds named series, a `UIChartComponent` on a plain `UIElement` draws the ones it lists.

## Data to widget

The way round of `UIVars`: `CoreManager::GetUIChartData().Add("foxes"_intern, time, count)`; the chart reads at its draw, keeps no data and writes none, so several charts may show one series and nobody holds an element. The store (`UIChartData`) is runtime data: not saved, cleared when a Play ends, main thread only. A series and the number of series are bounded, `SetLimit` makes a rolling window, a refused point stores nothing and says why. A new point asks for a frame of a loop with frames on demand.

A script feeds the same store with `bagi.charts.add(name, x, y)`, `limit(name, n)` and `clear(name?)`. A name new to the pool is charged to the binding's budget of `bagi.vars`: `add` and `limit` intern it, so a limit set before the first point holds, while `clear` of an unknown name does nothing.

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
| `grid`, `axisColor`, `gridColor`, `textColor` | transparent colours are shades of white, made for a dark plate |
| `readout` | the value under the pointer ("The pointer"); on unless written off |

Every colour may be a theme token. Titles and labels may hold `{#key}` and `{var}`; numbers and data names are shown as they are. The font size is the element's `fontSize`; the box behind the chart is the element's own.

- A name with no series draws nothing; a series of one point has no line (`Points` shows it).
- **No room, no text.** The plot keeps a least size; the height goes to the numbers, then to the legend, then to the titles, and a number or a name that would lie on its neighbour is left out. A test reads what was placed with `ForEachText`.
- A field written by code or in the inspector shows at the next draw with no `Invalidate()`. A token written into a live colour needs `ResetTheme()` of the element, as everywhere.

`ui_tree` answers `chart` for the element (`ui-control-api.md`): the data and the ranges of the moment, not what was last drawn.

## The pointer

With `readout` the chart takes the pointer, so its element is hit-testable and a press on it does not reach what is below; off, the pointer goes through unless the element takes it by itself. A mouse over the plot, or a finger held on it, shows a mark on one point of each series and a plate with the pointer's x and each value, named as in the legend.

- A line is read at the point whose x is nearest to the pointer's, a `Points` series at the point nearest on screen. Only points inside the shown ranges are read; over the labels and the legend, or with no point, there is nothing.
- The chart keeps the pointer's place only (`UIChartReadout`), so the answer follows new data under a still pointer. It goes with the hover: another element, a scroll view that takes the drag, a hidden, disabled or covered screen, another list item.
- Numbers keep two digits more than the step of their axis. The plate stays in the element's rect: a narrow one cuts the names, a low one drops the last series, and with no room for a number only the marks are left.
- A test reads it with `GetReadout()`.

## Reduction and cost

`UIChartMath` is pure. A line keeps of the consecutive points in one pixel column the first, lowest, highest and last, so peaks survive and a series whose x goes forward costs at most four corners a column whatever its length; a series whose x goes back and forth is not reduced that way. Marks are one per occupied pixel cell. A line is cut to the plot rect; its ink reaches half a width beyond it.

- A draw compares what the geometry was made from (series versions, rect, scale, fields, texts) and builds only when it moved, into buffers it keeps: a steady frame builds, lays out and allocates nothing. A frame with new points walks every point of the shown series for the ranges.
- A frame that appends to a series at its limit allocates nothing either, once the axes have shown their longest and most numbers: a text never laid out before may grow its buffers once.
- The line is triangles with a one-pixel ramp on each side; a renderer that asks for `GeometryDetail::Reduced` (SDL software, where every triangle is dear, `ui-shapes.md`) gets the core alone, jagged.

## What is not there

Zoom and pan, the heat map, HTML + CSS, bars and pies, a time or a log axis, a turned y title, anti-aliasing of the marks.
