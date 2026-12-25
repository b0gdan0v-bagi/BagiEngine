# UI: an element can have named states of its own, with their looks and transitions in the screen file

- Version: 1.41.0
- Entry: ui-named-states
- Date: 2026-12-25
- Bump: minor

## Added
- Named states: a word of the app (`hinted`, `warning`) that is on or off for one element and reaches inside it. A variant depends on one with `when="state:hinted"`, beside the size conditions; in HTML and CSS, `data-state="hinted:puzzle.hinted;warning"` declares the states and a class rule `.card.hinted` styles them.
- Two ways to turn a state on: a `UIVars` variable bound by the new `UIStatesComponent` or by `data-state`, or `UIElement::SetState()`, `UICanvasComponent::SetElementState()` and `SetElementStateByName()` from code, and `ui.SetElementState` from a bindings document.
- A variant can change the look too, not only the layout: colours, border, gradient, shadow, glow, opacity, the text colour and the tint of an image. A change eases by the element's `stateDuration`.
- Items of a list, a table and a tree have states of their own.
- `ui_tree` says which states of an element are on, and `ui_tree` and `content_validate` check a screen with each state on.

## Changed
- `@media` blocks of a screen's CSS now take `:hover` and the other rules with a pseudo-class; they were left out before.
