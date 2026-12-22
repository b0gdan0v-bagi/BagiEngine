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

- **A page's value is its `name`.** When the variable names no page, the first visible child shows, so an editor preview and a screen before the app set the variable are not empty; the bar selects nothing then, so set the variable at start.
- **The other pages are hidden**, not merely undrawn: no rect, no hit, no findings. `visible="false"` on the named page wins and nothing shows.
- **Give the `UIPages` an anchor layout.** A page with a `UITransitionComponent` stays laid out while it leaves, so in a stack it and the page that arrives would both take room.
- **The size matrix sees only the shown page:** a screen test sets the variable once per tab and runs the matrix for each.
