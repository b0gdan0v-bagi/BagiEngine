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
| `scrollBar` | `Auto` (default), `Always`, `Never` | when the bar shows: while the view moves and a moment after, whenever the content is larger than it, or not at all |
| `thumbColor` | a colour or a theme token | the fill of the thumb; transparent is a translucent grey |

`blocksInput` is true by default. A list is a stack along the axis; a grid is a wrapping horizontal stack (`wrapChildren="true"`) in a vertical view. In HTML + CSS it is a container with `overflow: auto` (`ui-web.md`).

## Clipping

- The view cuts its content to its rect, a rectangle whatever the corners of its box: the draw list pushes a renderer clip after the view's own box and components, and nested views intersect.
- A point outside the view hits nothing inside it and reaches what is below the view. `UICanvasLayout::VisibleRect(element)` is what is left to see of a rect; a point of a test or a tool is taken inside it.
- The list of a popup whose owner is in a view is not cut: it is drawn over the whole tree.
- The validator checks the view itself like any element. What is below it is not checked against the canvas, the safe area or the scene's view, only across the axis of its nearest view (`OutsideScrollView`); a `region` there is `RegionIgnored`.

## Layout

- The direct children are laid out against the view's rect by the view's own `layout`; the `region` of anything below a view is ignored.
- The content reaches from the start of the view to the far edge of the farthest visible direct child, plus the trailing padding of a stack. A percent size along the axis is of the view (a child of `height="100%"` is one page).
- **`rect` is where an element is shown**, scrolled or not. The layout places the content shifted by the offset; `ScrollTo` / `ScrollToItem` move the rects of the subtree in place, with no `Invalidate()`. Code that reads a rect knows nothing about scrolling; code that keeps one across frames reads it again. A list also gives the items that leave at one end their next index when the offset changes (`ui-virtual-list.md`).
- The offset is runtime state: not saved, not reflected. The layout never changes it, so a probe of another shape (the editor's device outlines, the validator's matrix) loses nothing; after content shrank it can be past `GetMaxOffset()`.
- `ScrollTo` cuts to the extents of the last layout, so a screen that was never laid out stays at 0.

## Motion and snap

How an offset moves is `UIScrollModel`, pure and one axis, held by the view; its constants are there. Every motion is computed in closed form, so the frame rate does not change where it ends.

- A drag past an end follows less and less. A release there springs back and never crosses into the content.
- A release flings at the speed of the last moments of the drag (a finger held still releases with none); a fling into an end bounces.
- The wheel glides to a target that further notches move on; a notch is one item with `snap`, parts of a notch add up to it.
- With `snap` a release goes to the point nearest to where the fling would end. The layout finds the points (the visible direct children); both ends of the range are points too, so the last items can be reached whole.
- An offset left outside the range at rest (the content shrank) is cut by the next `Advance`.

## The bar

- A pill thumb over the trailing edge of the content (right of a vertical view, foot of a horizontal one): it takes no room in the layout, and past an end of the range it stays at that end.
- It is drawn by `UIElement::DrawOverlay`, which the draw list calls once the subtree is drawn and the clip of the view is popped. A view another one cuts may put it at the edge that shows (`GetBarArea`, the rows of a table: `ui-table.md`).
- An `Auto` bar runs on game time, so a paused game keeps it. The canvas sleeps while it lingers and wakes for the fade.
- A press on the strip along the edge of a **shown** bar takes the thumb: no slop, no rubber band, nothing below is pressed (so content under the strip of an `Always` bar cannot be clicked). The thumb follows from where it was taken, with no jump to the pointer. A release goes to a snap point with `snap`. Where the strips of nested views meet, the outer one wins.

## Pointer and wheel

`UIScrollGesture`, a member of the canvas, picks the view. The views of a gesture are those from the element under the pointer up to the popup that holds it, or to the root; a disabled, hidden or transition-locked one is none of them.

- A press that stays within the slop is the element's as ever. Past it, the innermost view whose axis is the direction of the move and whose content is larger than it takes the drag: the pressed element is let go with no click. A view keeps its drag at its end (it bounces), it does not hand it to an outer one.
- A component that uses a drag keeps it (`UIComponent::ClaimsDrag`): a slider sideways, a text field that is typed into sideways. The slider has set its value at the press already.
- A press on a view that moves on after a release stops it and presses nothing; a wheel glide is stopped and the press goes on.
- While a view is tracked, another pointer is treated as for any held press of the canvas (`src/Modules/BECore/UI/CLAUDE.md`, "One press, one pointer"), so its drag of the game stays the game's. A motion of the tracked pointer with no button held ends the gesture: its release was lost.
- A component of the hit element that uses the turn (`UIComponent::OnWheel`, a chart with `zoom`) is asked first. Else the wheel goes to the innermost view that can still move that way. A vertical one takes `dy`, a horizontal one `dx`, and `dy` too when no vertical view of the chain has content larger than it. The values are SDL's, so the system's natural scrolling stays.
- A wheel over an open popup does not move what holds it; a view that starts to move closes a popup it is not inside.
- The draw moves the views by the game time of the frame (a paused game has no inertia, a drag still follows) and asks for the next one while one moves. A canvas that takes no input, and a view that is disabled (itself or through an element above it) or locked, lose the drag and the inertia; a glide (of the wheel or of `ScrollTo`) still runs. A view with no rect (hidden, in a closed popup) has nothing to glide over: it is at the target at once and asks for no frame.
- `ScrollTo` / `ScrollToItem` with `animated` glide and wake the loop by themselves.
