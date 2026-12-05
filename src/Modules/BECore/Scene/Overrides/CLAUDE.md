# Overrides of a node reference

What a `<node ref>` of a scene file, or of `Scene::InstantiateNode`, changes of its node file. `ApplyNodeOverrides` (`../SceneNodeFiles.h`) is the one entry: every loader, check and cook expands through it. `NodeOverridePath` (paths) and `NodeOverridePatch` (the field rule and the patch elements) are pure pugixml; `NodeOverrideDiff`, the save side, also asks the reflection.

## Format

```xml
<node ref="nodes/MahjongSetup" name="Setup" layer="3">
  <components>
    <component type="UICanvasComponent" visible="true">
      <patch-set at-path="elements[Plate].children[SeatLevel0]" visible="false"/>
      <patch-remove at-path="elements[Dim]"/>
      <patch-add at-path="elements[Plate].children[Extra]" after="TitleRow"><element type="UIElement" name="Extra"/></patch-add>
    </component>
  </components>
  <patch-add at-path="components[type=TextComponent]"><component type="TextComponent" text="hi"/></patch-add>
  <patch-remove at-path="components[type=QuadRendererComponent]"/>
  <patch-set at-path="children[Label].components[type=TextComponent]" text="x"/>
</node>
```

- `name` and `layer` replace the node's. A `<component type>` replaces fields of the file's component of that type; a type the file lacks drops the reference (adding a component is a `patch-add`).
- **A field is replaced whole, in either spelling** (`color="1,2,3,4"` or `<color .../>`), by a `<component>` and by a `patch-set` alike: no deep merge, and an empty child element stands for a field back at its default (over one the target writes as an attribute, the attribute just goes: the strict readers of a cook report an element nothing asks for).
- The patch elements have a `-` in their names, which no C++ field has, so neither they nor `at-path` collide with a field.
- **Where a path starts:** inside a `<component>` at that component element; in a patch element that is a child of `<node>` at the node element.
- **Order:** each `<component>` (its whole fields, then its patch elements), then the patch elements of the node, in document order. So a later patch may name what an earlier one added.

## Paths

`step ('.' step)*`, `step := field ('[' (attr '=')? value ']')?`. Without a selector the step is the **only** child element `field`. With one it is the first element child of the only child element `field` (the list) whose attribute `attr` (default `name`) equals `value`. A `.` or `=` inside the brackets is part of the value; a bracket cannot be.

## The patch elements

| Element | Does |
|---------|------|
| `patch-set` | Every attribute but `at-path` and every child element is written onto the element at the path |
| `patch-remove` | The element at the path goes; an emptied list element stays |
| `patch-add` | Its one child element, which the selector of the last step must match, goes into that step's list, made when the parent lacks it; `after="sel"` or `before="sel"` (what stands between brackets, one of the two) places it, else it goes to the end |

## Errors and warnings

- **A malformed patch drops the reference**, as any bad override does, and nothing is applied: an unknown `patch-*` element, no or a malformed `at-path`, a `patch-set` that sets nothing, sets a field in both spellings or holds a patch element, a `patch-remove` with content or another attribute, a `patch-add` with another attribute, both anchors, no selector at the end, not exactly one element, an element its selector does not match, or a `<node ref>` anywhere in it.
- **A target that is not there is a warning**, because the usual cause is a node file that changed and its instances should survive that: the patch is skipped. So is a `patch-add` whose parent is missing, whose list holds the key already or whose `field` is no single list there; a missing anchor adds at the end. A load and `InstantiateNode` log it, `content_validate` reports a `Warning`, and the cook fails on it.

## The diff

`AppendNodeOverrideDiff` compares three trees: the **normal form** (what `XmlSerializer` writes) of what the file loads as and of the live object, and the file's own element. The two normal forms say what differs; the file's element says which paths exist, since a file may leave defaults out or spell a field another way. A path only leads through elements the file has: else the field is written whole one level up.

- **Walked:** lists and maps, and an object held by value or pointer whose class is registered (`TypeRegistry`; a pointee by its `type`). Everything else is replaced whole: a value type such as a colour or a quaternion is not registered, and a mix of two sources of it would be no value of its own. So is what a hand-written accessor writes (`ValueShape::Leaf`).
- **List keys:** `type` for items named `component`, `key` for a map, else the first of `name`, `id`, `key`. Every item of all three trees needs it, non-empty, unique in its list and free of `[`, `]`, `=`, and the file has to hold every item its load gives.
- A list with no such key, whose kept items changed their order, or whose new item has a key the file already holds (an item its load drops) is replaced whole. Items of one key and another `type` / `index` are a remove and an add.
- One list gives its removes, then the changes of kept items, then the adds in live order, each placed `after` the item before it (the first `before` the next kept one) unless it goes to the end.
- `NodeOverrideDepth::WholeFields` walks nothing: the fallback of a writer whose deep result does not load as the object.

## Components and child nodes

`AppendNodeTreeDiff` compares a node with its file item by item and never replaces a list of either whole; what cannot be said item by item makes the writer keep no reference.

- **Components** pair by type: a `<component>` override of a kept one of the node itself, patches under `children[..]` for one of a child, `patch-remove` and `patch-add` (the new element with its defaults left out) for the others. Refused: kept ones in another order; a type a node holds more than once whose components differ, since a selector reaches only the first.
- **Child nodes** pair by `name`, to any depth, and what differs below a kept one are patches under `children[Name]`: its own fields (`layer`, those of a subclass), its components, its children. Another `type` under one name, and a rename, are a remove and an add. Refused: lists that differ and whose names do not tell their items apart; kept ones in another order.
- Generated nodes are on neither side. Which fields a component saves is asked of the live one at the same place on both sides (`IComponent::IsFieldSaved`).

