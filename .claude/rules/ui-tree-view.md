---
paths:
  - "src/Modules/BECore/UI/UITreeView*"
  - "src/Modules/BECore/UI/UITreeRows*"
  - "src/Modules/BECore/UI/UITreeSource*"
  - "src/Modules/BECore/UI/UITreeVariables*"
  - "tests/BECore/UITreeView*"
  - "tests/BECore/UITreeRows*"
---

# The tree view

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`. A tree is a list of its visible rows, so the template, the pool, refresh and recycle of `ui-virtual-list.md` hold for it; `UITreeRows` is the pure model of those rows.

```xml
<element type="UITreeView" name="Assets" bind="assets" selectionBind="assetSel" selectAction="PickAsset" multiSelect="true" renameAction="RenameAsset" indent="20" height="100%">
  <children>
    <element type="UIElement" height="32" layout="Stack" direction="Horizontal" selectedColor="80,110,180,255">   <!-- the row template -->
      <children>
        <element type="UIElement" width="24" height="24"><components><component type="UIImageComponent" sprite="{.icon}"/></components></element>
        <element type="UIElement" flex="1" height="100%">
          <children>
            <element type="UIElement"><components><component type="UITextComponent" text="{.name}"/></components></element>
            <element type="UIElement" visible="false" color="30,30,40,255">   <!-- the rename field -->
              <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="assetName"/></components>
            </element>
          </children>
        </element>
        <element type="UIElement" width="40" height="100%"><components><component type="UITextComponent" text="{.badge}"/></components></element>
      </children>
    </element>
  </children>
</element>
```

## In HTML

```html
<div id="Assets" data-widget="tree" data-bind="assets" data-select="assetSel" data-select-action="PickAsset" data-multi data-rename-action="RenameAsset" data-indent="24">
  <div id="Row">
    <img src="{.icon}">
    <div id="Caption"><span>{.name}</span><input data-bind="assetName" hidden></div>
    <span>{.badge}</span>
  </div>
</div>
```

It compiles to the XML above (the rules of the front-end: `ui-web.md`):

- `data-select` is `selectionBind`, `data-select-action` `selectAction`, `data-rename-action` `renameAction`, `data-indent` `indent`; `data-multi` is `multiSelect` unless it says `false`.
- The computed `color` of the tree, an inherited one too, is `arrowColor`, as CSS paints a disclosure marker with the text's colour.
- `:hover`, `:active`, `:disabled` and `:checked` of the row template are its four fills; `:checked` is the chosen row.
- `gap`, `padding` (both with `display: flex`), `-be-scroll-bar`, `-be-scroll-snap` and `-be-thumb-color` are a list's. What asks for anything but one column that scrolls down (`flex-direction: row`, `flex-wrap`, `align-items`, `overflow-x` alone) is reported.
- A row template that is a text, a picture or a control of its own is reported: only the children of a row are indented.
- `data-action` of a row template is not read (it is reported): the click of a tree is its choice. A `UIInputClicker` on the row template is written in XML only.

## Nodes and rows

- **A node is its key**, a `PoolString`; the empty key is the root, which has no row. The rows are the root's children and, depth first, the children of every expanded node.
- **What is expanded** is runtime state of the view, like a scroll offset: not saved, and kept by key while the data or the source changes. From C++: `SetExpanded`, `IsExpanded` and `Reveal(node)`, which expands the ancestors and scrolls the row into view (a tree that is not laid out only expands). All show with no `Invalidate()` and no layout of the canvas; the pool can grow then, outside a layout.
- **Children are asked when a node is first shown expanded** and kept; a collapse keeps them and what was expanded below. A version that moved asks the levels on the screen again, and the rows are made again only when one differs.
- **A source is not trusted:** the rows end at `UITreeRows::kMaxRows` and `kMaxDepth`, and an empty key or one that has a row already is left out, with one warning.
- A row is recycled when it shows another node, so a row above an expanded one keeps its pointer state.

## The source

A `UITreeSource` (C++) is given with `SetTreeSource(source)`; `UIListView::SetSource` does nothing to a tree. `HasChildren` answers for every node of a listed level without listing it, `GetParent` is what `Reveal` walks, `FindKey` turns the text of a key into the key for the control API (the default finds what was interned before: a source that composes its keys only when asked overrides it), and `BindItem(node, row)` has the contract of a list's. It holds no pointer to the canvas or the view.

## From variables

With no source the tree is data in `UIVars` alone: `bind` holds the number of root nodes, the key of a node is its index path (`2`, `2.0`), `<bind>.<key>` holds its number of children (read like `bind`, so anything but a finite whole number of 1 or more is none) and `<bind>.<key>.<field>` what it shows. In the row template `{.x}` and `.x` name `<bind>.<key>.x`, and `$index` is the key (the token table of `ui-virtual-list.md`). With a source, an empty `bind` leaves `{.x}` and `.x` as written.

The variables have one version for all, so a change of any of them asks every level on the screen again, which is work per shown row and not per row in view.

## The row

- The box of a row spans the view, whatever its depth. Its **children** are laid out right of `indent * (depth + 1)` units; a component on the template's own element is not indented, so what a row shows goes into children.
- The triangle of a node with children stands in the last `indent` units of that space, right when collapsed and down when expanded, in `arrowColor` (a grey when transparent), cut to the view.
- A row gives and owns the state look by itself (`UIElement::stateOwner`): the fills of the template show, and its texts and pictures follow the row's state, with no `UIInputClicker`. A clicker with `stateLook="false"` keeps the box still.
- All rows have the template's size. A tree is one vertical column: `scrollAxis` and `wrapChildren` are not read. `spacing`, `padding`, `scrollBar` and `thumbColor` are the list's.

## The pointer and the choice

- A row takes clicks. A click left of the content of a node with children toggles it and does no more; a click elsewhere on the row chooses the node and then does what a click on the row does anyway, so a `UIInputClicker` of the template still acts. A second click of a double one chooses no more: it renames a node that can be renamed, else toggles one with children. A button inside a row takes its own click, and a drag scrolls.
- **The choice is the app's**, as for every widget. A row is marked `selected` from the variable `selectionBind` names (keys separated by spaces), else from `source->IsSelected`.
- A choice calls `source->Select` and then emits `selectAction` once, with the value `key` (only this one), `+key` (add) or `-key` (remove): an app with no source keeps the set from these.
- With `multiSelect`, Ctrl or Cmd toggles and Shift takes a range: the rows from the node of the last choice that was no range. The source is asked for each node of a range, the action names the clicked one alone, so an app that keeps the set itself has no range. A touch has no modifiers.
- `UITreeView::Select(node, UITreeChoice)` chooses from code as a click does. A disabled tree neither chooses nor toggles, and its rows are drawn disabled: the tree writes `groupDisabled` of the shown rows at each draw, so a source cannot disable one row with it.

## Rename

- The rename field is the first element below the root of the row template that has a `UITextFieldComponent`. Author it `visible="false"` over the caption, with an opaque `color`: the tree shows it in the renamed row only.
- A node can be renamed when there is such a field and `source->CanRename(key)`, or, from variables, `renameAction` is set and the field has a `bind`. The name is `source->GetName(key)`, from variables `<bind>.<key>.name`.
- A double click on such a node, or `UITreeView::BeginRename(node)`, starts it. The canvas gives the field the keyboard at its next draw, with the name selected; `GetRenaming()` says which node it is. The tree holds no pointer to the canvas.
- Enter calls `source->Rename(key, name)` and then emits `renameAction` with the key. An app with no source reads the name from the variable of the field on that action. Give the field a variable of its own and not `.name`: every key writes it, also in a rename that is then cancelled.
- Every other end cancels with no event: Escape, a press elsewhere, the row leaving the view, a collapsed ancestor, data that moves the node to another row, another source, `UICanvasComponent::Invalidate()`, `CancelRename()`, a disabled tree.
