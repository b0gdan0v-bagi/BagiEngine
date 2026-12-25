---
paths:
  - "src/Modules/BECore/UI/UIList*"
  - "tests/BECore/UIList*"
---

# The virtual list and grid

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`; what a scroll view does, which a list is: `ui-scroll.md`; `ui_tree` and `ui_click` by item: `ui-control-api.md`.

`UIListView` is a `UIScrollView` that shows N items of one template and keeps alive only those near the view. One element is both the list and the grid. In HTML + CSS it is `data-widget="list"` (`ui-web.md`).

```xml
<element type="UIListView" name="Heroes" bind="heroes" height="100%" spacing="8" padding="12">
  <children><element type="UIElement" height="72"> ... </element></children>
</element>
```

The items come from a `UIListSource` (C++) given with `SetSource(source)`, or with none from the variables of `bind`; a live canvas needs no `Invalidate()` for a source or for new data.

## The template and the items

- **`children[0]` is the item template.** It is authored, saved and edited like any element, and never laid out, drawn or hit: its `rect` stays empty. Further authored children are reported once and ignored.
- **The items are copies of it**, made from its serialized form, so they are no part of the authored tree and nothing saves, diffs or edits them. A change of the template (the inspector, a variant's override of an element in it) makes them anew at the next variant run; any other `Invalidate()` keeps them and binds them again, so an open dropdown in an item stays open.
- **The shown-children invariant:** `UIElement::GetShownChildren()` is what is on the screen (a list: its items, a tree: its visible rows (`ui-tree-view.md`), a table: its header row and body (`ui-table.md`), elsewhere `children`). **Every walk of the live tree reads it** (layout, draw list, hit test, visible rect, popups, scroll views, validator, `FindPathTo`); **every walk of the authored tree reads `children`** (save, variants, `FindByName`, prefab overrides, file documents, editor tools). Shown child `k` is item `first + k`, and each one holds a real item.
- An item takes `active` and `activePaint` of the template, so a variant reaches it. `style.visible` of an item (what the source writes) stands, unless a variant changes that element of the template.
- The editor's pick treats a list as a leaf.
- `UIPages` and `UITransitionComponent` inside an item are not supported; a list inside an item is untried.

## Sizes

- **All items have the template's size.** Along the axis it is required (`height`; `width` for a horizontal list). Across it is the template's, else the content box. `min*`, `max*` and `aspectRatio` count as in a stack. A template with no size shows nothing and is logged once.
- `wrapChildren="true"` makes a **grid**: as many columns as fit, and the template needs both sides. The last row may be partial.
- `spacing` (not negative) and `padding` are the ordinary ones; `layout` is ignored.
- A hidden view, or one with no size, makes no items.
- The count and the pool are bounded (`UIListView::kMaxItemCount`, `kMaxPoolItems`). The pool grows at a layout only (a tree's also when rows appear) and never shrinks.

## The source

`UIListSource` (`UIListSource.h`) answers `GetCount()`, `GetVersion()` and `BindItem(index, item)`. `BindItem` adds and removes no element or component and **writes every field it ever writes, for any index**: an element shows one index after another. It runs after the list resolved the template's tokens, so what it writes stands. A source holds no pointer to the canvas or the list.

## Items from variables

With no source the list is data in `UIVars` alone: the variable `bind` names holds the count (anything but a finite whole number of 1 or more is 0), and item `i` (from 0) has the variables `<bind>.<i>.<field>`. An empty `bind` shows nothing. The template names them by tokens, which each item gets resolved (`UIListItemScope`):

```xml
<element type="UIListView" name="Heroes" bind="heroes" height="100%">
  <children>
    <element type="UIElement" height="72">
      <components>
        <component type="UIInputClicker" action="PickHero" value="$index"/>
        <component type="UIBadgeComponent" bind=".news"/>
      </components>
      <children>
        <element type="UIElement" height="32"><components><component type="UITextComponent" text="{.name}, level {.level}"/></components></element>
        <element type="UIElement" width="48" height="48"><components><component type="UIImageComponent" sprite="{.icon}"/></components></element>
        <element type="UIProgressBar" bind=".health" maxValue="100" y="40" height="8"/>
      </children>
    </element>
  </children>
</element>
```

| Token | Where | Becomes |
|-------|-------|---------|
| `{.x}` | a text: `text` of a text and a tooltip, `placeholder` of a text field | `{heroes.3.x}`, expanded like any variable of a text |
| `{$index}` | the same texts | `3` |
| `.x` at the start | `bind` of a progress bar, badge, counter, toggle, slider, text field, segmented group and dropdown, and a variable of a `UIStatesComponent` | `heroes.3.x` |
| `$index` | `action` and `value` of a clicker, `action` of a toggle, slider, text field and dropdown | `3` |
| `{.x}` as the whole field | `sprite` of an image and a panel | the value of `heroes.3.x` |

- **A click says its item only through `$index`** in `action` or `value`. A toggle and a slider emit values of their own, so theirs can say it only in `action`.
- A translation is not substituted: a `{#key}` whose string holds `{.x}` shows nothing there.
- The names of a field are made for every item when the count changes, so a scroll makes none.
- With a source the count is the source's, and `bind` still resolves the tokens; an empty `bind` leaves `{.x}` and `.x` as written.

## Item states

A `state:` variant (`ui-states.md`) holds item by item: `<component type="UIStatesComponent" bind="hinted:.hinted"/>` in the template turns `hinted` on for the item whose `heroes.3.hinted` is `true`, and a source turns a state on with `item.SetState` in `BindItem`, for any index. A row of a table or a tree is the same.

- **Who has it in an item:** an element of the item or one above it in the item, the elements of the template they copy (code's `SetState` on the template, by name, holds for every item), the list and what is above the list.
- **Order** is the variants' list order: an item whose states ask for it starts from the template's authored style and takes the matching variants again.
- An item whose states moved is bound again (`BindItem`); an unrelated variable binds nothing again for them. A `SetState` on an item from outside `BindItem` is gone once its element takes another index.
- A state of one item does not change the size or the place of the item itself: all have the template's.

## Refresh and recycle

An element of the pool serves one index after another, so two things are kept apart:

- **Refresh: same index, other data** (`GetVersion()` moved, a variable changed while the list reads them, that is with no source or a `bind`, or an `Invalidate()`). The item is bound again in place and keeps its hover, press, focus, blends and what its components keep. A bind that shows or hides an element makes the draw list again, with no layout of the canvas.
- **Recycle: another index** (the list scrolled, or the source is another). Before the bind, every element of the item forgets what belonged to the other one (`UIElement::Recycle`): hover, press, the state blend, an open popup, the scroll offset of a view, and what each component drops in `UIComponent::OnRecycled` (a counter, a tint blend, a slider's last value, a text field's edit). `selected` and `groupDisabled` are written by their components at every draw.

**A component or control with a field that may hold a token overrides `BindItemTokens`.**

**A component that keeps state about what its owner shows overrides `OnRecycled`** (no allocation there: it runs while a list scrolls). **Who holds an element across frames to finish a gesture** keeps `UIElement::recycleStamp` with it and lets go when it moved, also for an item that is shown no more: the canvas's press (a held slider or a click of a recycled item ends), its tooltip, the views of a scroll gesture.

Another count, or another source, lays the canvas out again; a new index alone does not. So does a variant run, hence the editor's other device shapes can recycle the items of the live list.

A scroll binds, lays out and hides only the items that got another index; the rest move to where their index is. Past what the source and the elements themselves allocate, it allocates nothing.

**The items are drawn and hit in index order**, so what sticks out of an item (a badge, a shadow) lies the same whatever was scrolled before: a scroll that turns the pool makes the draw list again, with no layout of the canvas.
