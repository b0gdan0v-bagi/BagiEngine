# A chart's axes can be turned off

- Version: 1.85.0
- Entry: ui-chart-no-axes
- Date: 2026-12-27
- Bump: minor

## Added
- `UIChartComponent` has the field `axes` (on unless written off; `data-axes` in an HTML screen). Off, a chart draws no axis lines, grid, numbers or axis titles, and the plot takes the whole element: a small line of numbers in a HUD. The legend, the readout and the zoom keep their own switches.
