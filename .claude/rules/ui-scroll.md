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

`blocksInput` is true by default. A list is a stack along the axis; a grid is a wrapping horizontal stack (`wrapChildren="true"`) in a vertical view.

## Layout

- The direct children are laid out against the view's rect by the view's own `layout`; a `region` of a direct child is ignored.
- The content reaches from the start of the view to the far edge of the farthest visible direct child, plus the trailing padding of a stack. A percent size along the axis is of the view (a child of `height="100%"` is one page).
- **`rect` is where an element is shown**, scrolled or not. The layout places the content shifted by the offset; `ScrollTo` / `ScrollToItem` move the rects of the subtree in place, with no `Invalidate()`. Code that reads a rect knows nothing about scrolling; code that keeps one across frames reads it again.
- The offset is runtime state: not saved, not reflected. The layout never changes it, so a probe of another shape (the editor's device outlines, the validator's matrix) loses nothing; after content shrank it can be past `GetMaxOffset()`.
- `ScrollTo` cuts to the extents of the last layout, so a screen that was never laid out stays at 0.
