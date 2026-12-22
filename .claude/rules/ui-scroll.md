---
paths:
  - "src/Modules/BECore/UI/UIScroll*"
  - "tests/BECore/UIScroll*"
---

# The scroll view

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`; the validator and layout: `ui-layout.md`.

`UIScrollView` is an element whose content may be larger than its rect. It is a class, not a component: layout is what no component can hold.

```xml
<element type="UIScrollView" name="List" width="320" height="50%" scrollAxis="Vertical" layout="Stack" direction="Vertical" spacing="8" padding="12">
  <children> ... </children>
</element>
```

| Field | Values | Does |
|-------|--------|------|
| `scrollAxis` | `Vertical` (default), `Horizontal` | the one axis the content moves along; both at once is a view in a view |
| `snap` | `None` (default), `Start`, `Center` | where the offset comes to rest: with a direct child at the start of the view (behind a stack's leading padding) or in its middle |

`blocksInput` is true by default. A list is a stack along the axis; a grid is a wrapping horizontal stack (`wrapChildren="true"`) in a vertical view.

## Clipping

- The view cuts its content to its rect, a rectangle whatever the corners of its box: the draw list pushes a renderer clip after the view's own box and components, and nested views intersect.
- A point outside the view hits nothing inside it and reaches what is below the view. `UICanvasLayout::VisibleRect(element)` is what is left to see of a rect; a point of a test or a tool is taken inside it.
- The list of a popup whose owner is in a view is not cut: it is drawn over the whole tree.
- The validator checks the view itself like any element. What is below it is not checked against the canvas, the safe area or the scene's view, only across the axis of its nearest view (`OutsideScrollView`); a `region` there is `RegionIgnored`.

## Layout

- The direct children are laid out against the view's rect by the view's own `layout`; the `region` of anything below a view is ignored.
- The content reaches from the start of the view to the far edge of the farthest visible direct child, plus the trailing padding of a stack. A percent size along the axis is of the view (a child of `height="100%"` is one page).
- **`rect` is where an element is shown**, scrolled or not. The layout places the content shifted by the offset; `ScrollTo` / `ScrollToItem` move the rects of the subtree in place, with no `Invalidate()`. Code that reads a rect knows nothing about scrolling; code that keeps one across frames reads it again.
- The offset is runtime state: not saved, not reflected. The layout never changes it, so a probe of another shape (the editor's device outlines, the validator's matrix) loses nothing; after content shrank it can be past `GetMaxOffset()`.
- `ScrollTo` cuts to the extents of the last layout, so a screen that was never laid out stays at 0.

## Motion and snap

How an offset moves is `UIScrollModel`, pure and one axis, held by the view; its constants are there. Every motion is computed in closed form, so the frame rate does not change where it ends.

- A drag past an end follows less and less. A release there springs back and never crosses into the content.
- A release flings at the speed of the last moments of the drag (a finger held still releases with none); a fling into an end bounces.
- The wheel glides to a target that further notches move on; a notch is one item with `snap`, parts of a notch add up to it.
- With `snap` a release goes to the point nearest to where the fling would end. The layout finds the points (the visible direct children); both ends of the range are points too, so the last items can be reached whole.
- An offset left outside the range at rest (the content shrank) is cut by the next `Advance`.
