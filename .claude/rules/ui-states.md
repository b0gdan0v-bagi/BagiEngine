---
paths:
  - "src/Modules/BECore/UI/UIState*"
  - "src/Modules/BECore/UI/UIVariant*"
  - "tests/BECore/UIStates*"
  - "tests/BECore/UIWebStates*"
---

# Named states of UI elements

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`. Variants: `ui-layout.md`, "Layout".

A named state is a word of the app (`hinted`) that is on or off for one element. It is no part of the visual state (`hovered`, `pressed`, `selected`, disabled, checked), which the canvas and the controls set and `UIStateLook` draws. A variant depends on it through `when="state:hinted"`, which takes size parts beside it (`state:hinted;orientation:portrait`).

- **Who has it.** `state:S` holds for the element an override names when S is on for it **or for an ancestor** of it (CSS `.card.hinted .title`). A state on one card leaves the title of the next card alone. The items of a list, a table and a tree have states of their own (`ui-virtual-list.md`, "Item states").
- **On.** S is on for an element while code holds it on **or** its bound variable is `true`; no `Invalidate()` either way.
  - Code: `UIElement::SetState(S, on)` (also from a script), by name `UICanvasComponent::SetElementState` / `SetElementStateByName`, from a bindings document `ui.SetElementState`. Runtime: not saved, turned off by `Recycle`.
  - Variable: `<component type="UIStatesComponent" bind="hinted:puzzle.hinted;warning:timer.low"/>` (`UIVars`), saved with the screen. `SetState(S, false)` does not turn off what a variable holds.
- **Several states.** All parts of one `when` hold, each by the element or any ancestor. Variants apply in list order, size and state variants alike, a later one wins.
- **Look.** A variant also overrides colours, the box and the opacity (`ui-layout.md`, "Layout"): into `UIElement::activePaint`, never into the authored fields, so a save keeps those. Named states change the authored base and the built-in looks are then derived over that base by `UIStateLook` (disabled over pressed over hovered, over selected): an authored `hoverColor`, `pressedColor` and so on stays unless a variant overrides it too.
- **Eased.** A change eases over the element's `stateDuration` (`ui-transitions.md`, "The smooth state"), 0 snaps. `textColor` reaches the `UITextComponent`, the text field and the dropdown arrow of the element named, `tint` its `UIImageComponent`; neither reaches its children. `UIVariants::Apply` marks every element a variant can repaint (`MarkRepaintable`), on or off, so the first change eases too.
- A state variant that sets `visible` shows or hides the element through its `UITransitionComponent`, like any variant. No state name is special.
- **Validated.** `UICanvasLayout::ValidateStates` (`ui_tree`, `content_validate`, `ValidateOnMatrix`) checks the screen as it stands and then with each state its variants name on for every element, one state at a time: what only two states together break is not found. A finding says its `state`.
- A view variant of a scene (`SceneViewVariant`) takes no state: it is a load error.
- In HTML + CSS a state is declared by `data-state` and styled by a class rule (`ui-web.md`, "Named states").
