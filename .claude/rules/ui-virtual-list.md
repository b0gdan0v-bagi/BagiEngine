---
paths:
  - "src/Modules/BECore/UI/UIList*"
  - "tests/BECore/UIList*"
---

# The virtual list and grid

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`; what a scroll view does, which a list is: `ui-scroll.md`.

`UIListView` is a `UIScrollView` that shows N items of one template and keeps alive only those near the view. One element is both the list and the grid.

```xml
<element type="UIListView" name="Heroes" bind="heroes" height="100%" spacing="8" padding="12">
  <children><element type="UIElement" height="72"> ... </element></children>
</element>
```

The items come from a `UIListSource` (C++): `SetSource(source)`, and `Invalidate()` on a live canvas.

## The template and the items

- **`children[0]` is the item template.** It is authored, saved and edited like any element, and never laid out, drawn or hit: its `rect` stays empty. Further authored children are reported once and ignored.
- **The items are copies of it**, made from its serialized form, so they are no part of the authored tree and nothing saves, diffs or edits them. A change of the template (the inspector, a variant's override of an element in it) makes them anew at the next variant run; any other `Invalidate()` keeps them and binds them again, so an open dropdown in an item stays open.
- **The shown-children invariant:** `UIElement::GetShownChildren()` is what is on the screen (a list: its items, elsewhere `children`). **Every walk of the live tree reads it** (layout, draw list, hit test, visible rect, popups, scroll views, validator, `FindPathTo`); **every walk of the authored tree reads `children`** (save, variants, `FindByName`, prefab overrides, file documents, editor tools). Shown child `k` is item `first + k`, and each one holds a real item.
- An item takes `active` of the template, so a variant reaches it. `style.visible` of an item (what the source writes) stands, unless a variant changes that element of the template.
- The editor's pick treats a list as a leaf.
- `UIPages` and `UITransitionComponent` inside an item are not supported; a list inside an item is untried.

## Sizes

- **All items have the template's size.** Along the axis it is required (`height`; `width` for a horizontal list). Across it is the template's, else the content box. `min*`, `max*` and `aspectRatio` count as in a stack. A template with no size shows nothing and is logged once.
- `wrapChildren="true"` makes a **grid**: as many columns as fit, and the template needs both sides. The last row may be partial.
- `spacing` (not negative) and `padding` are the ordinary ones; `layout` is ignored.
- A hidden view, or one with no size, makes no items.
- The count and the pool are bounded (`UIListView::kMaxItemCount`, `kMaxPoolItems`). The pool grows at a layout only and never shrinks.

## The source

`UIListSource` (`UIListSource.h`) answers `GetCount()`, `GetVersion()` and `BindItem(index, item)`. `BindItem` adds and removes no element or component and **writes every field it ever writes, for any index**: an element shows one index after another. A source holds no pointer to the canvas or the list.
