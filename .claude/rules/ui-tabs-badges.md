---
paths:
  - "src/Modules/BECore/UI/UIPages*"
  - "src/Modules/BECore/UI/UIBadge*"
  - "src/Modules/BECore/UI/UICounter*"
  - "tests/BECore/UIPages*"
  - "tests/BECore/UIBadge*"
  - "tests/BECore/UICounter*"
---

# Tabs with pages, badges, counters

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`; the controls and their fields: `ui-controls.md`.

## Tabs

A tab bar and its pages are two elements on one variable: a `UISegmented` (the bar) and a `UIPages` (the pages). There is no control that holds both, so the bar can stand anywhere. A click emits the segment's action, the app sets the variable, and both follow it.

```xml
<element type="UISegmented" name="Tabs" bind="tab" anchorMin="0,1" anchorMax="1,1" pivot="0.5,1" height="64" direction="Horizontal">
  <children>
    <element type="UIElement" name="TabHeroes" flex="1" height="64">
      <components><component type="UITextComponent" text="{#tab.heroes}" align="Center" verticalAlign="Center" wrap="false"/><component type="UIInputClicker" action="ShowTab" value="heroes"/></components>
    </element>
    <element type="UIElement" name="TabShop" flex="1" height="64">
      <components><component type="UITextComponent" text="{#tab.shop}" align="Center" verticalAlign="Center" wrap="false"/><component type="UIInputClicker" action="ShowTab" value="shop"/></components>
    </element>
  </children>
</element>
<element type="UIPages" name="Pages" bind="tab" anchorMin="0,0" anchorMax="1,1" margin="0,0,0,64">
  <children>
    <element type="UIElement" name="heroes" anchor="Stretch"/>
    <element type="UIElement" name="shop" anchor="Stretch"/>
  </children>
</element>
```

In HTML + CSS (`ui-web.md`) the same kind of screen, here with badges and a counter:

```html
<div id="Tabs" data-widget="segmented" data-bind="tab" style="display: flex">
  <button data-action="ShowTab" data-value="heroes" data-badge="badge.heroes">{#tab.heroes}</button>
  <button data-action="ShowTab" data-value="shop" data-badge="badge.shop" data-badge-kind="count">{#tab.shop}</button>
</div>
<div id="Pages" data-widget="pages" data-bind="tab">
  <div id="heroes"></div>
  <div id="shop"><span data-counter="gold"></span></div>
</div>
```

- **A page's value is its `name`.** When the variable names no page, the first visible child shows, so an editor preview and a screen before the app set the variable are not empty; the bar selects nothing then, so set the variable at start.
- **The other pages are hidden**, not merely undrawn: no rect, no hit, no findings. `visible="false"` on the named page wins and nothing shows.
- **Give the `UIPages` an anchor layout.** A page with a `UITransitionComponent` stays laid out while it leaves, so in a stack it and the page that arrives would both take room.
- **The size matrix sees only the shown page:** a screen test sets the variable once per tab and runs the matrix for each.

## Badges

`<component type="UIBadgeComponent" bind="badge.heroes"/>` on a button: a red dot, or with `kind="Count"` a pill with the number, centred on the top right corner and moved by `offsetX` / `offsetY`.

- **A badge tree is a tree of names, not of elements.** The count of `badge.heroes` is that variable and every `badge.heroes.*` added up. The app sets only the leaves (`badge.heroes.mage.upgrade`), and the tab, the item and the button that opens the window each bind a prefix. That works across canvases, for a closed window and for a list row that has no element.
- **What counts:** the whole part of a number of 1 or more; a flag is `1`. Text, a negative number and a removed variable count nothing, so clearing a leaf is `Set(..., 0)` or `Remove`.
- **Do not set a variable that is also a prefix** unless its number is meant to add to what is below it.
- The badge is drawn over the element's children, but it is part of the element: its opacity, its transition and a clip above it apply, so a button at the edge of a scroll view needs an offset inwards.
- A changed variable costs one walk of all the variables per drawn badge; a steady frame costs a comparison.

## Counters

`<component type="UICounterComponent" bind="gold"/>` beside a `UITextComponent`: that text shows the number of the variable instead of its own `text`, and rolls from the shown number to a new one in `duration` seconds of game time (0.5 by default, 0 shows it at once).

- **The number only.** A unit, a label and an icon are elements of their own beside it; there is no grouping or prefix.
- **The app sets the final value.** A roll is a picture: the variable holds the new number at once, so nothing waits for it.
- A whole target rolls in whole numbers, `2.50` with two decimals; at rest the text is the variable's, as the app wrote it.
- A text that is no number (`MAX`) and a variable nobody set (empty) are shown as they are, and the number after them does not roll. Set the variable before the screen opens.
- The first number a counter sees does not roll, and a hidden one rolls when it is shown again.
