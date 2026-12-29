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

- `name`, `layer` and `instanceId` replace the node's; `instanceId` is what references call the instance (`../CLAUDE.md`, "Object references"), its identity and not a change of the file's content. A `<component type>` replaces fields of the file's component of that type; a type the file lacks drops the reference (adding a component is a `patch-add`).
- **A field is replaced whole, in either spelling** (`color="1,2,3,4"` or `<color .../>`), by a `<component>` and by a `patch-set` alike: no deep merge, and an empty child element stands for a field back at its default (over one the target writes as an attribute, the attribute just goes: the strict readers of a cook report an element nothing asks for).
- Besides `ref` and those three attributes, a reference holds one `<components>` at most, whose only children are `<component type="..">`, and patch elements. Another attribute or child element, a second `<components>`, a `component` without `type`, a repeated `type` and a field of one component written in both spellings drop the reference; text and comments are ignored.
- `ApplyNodeOverrides` leaves a reference that a patch brings as written: only the expansion, which has a loader, replaces it ("Nesting").
- The patch elements have a `-` in their names, which no C++ field has, so neither they nor `at-path` collide with a field.
- **Where a path starts:** inside a `<component>` at that component element; in a patch element that is a child of `<node>` at the node element.
- **Order:** each `<component>` (its whole fields, then its patch elements), then the patch elements of the node, in document order. So a later patch may name what an earlier one added.

## Paths

`step ('.' step)*`, `step := field ('[' (attr '=')? value ']')?`. Without a selector the step is the **only** child element `field`. With one it is the first element child of the only child element `field` (the list) whose attribute `attr` (default `name`) equals `value`. A `.` inside the brackets is part of the value, and so is an `=` after the one that ends `attr`; a bracket cannot be.

## The patch elements

| Element | Does |
|---------|------|
| `patch-set` | Every attribute but `at-path` and every child element is written onto the element at the path |
| `patch-remove` | The element at the path goes; an emptied list element stays |
| `patch-add` | Its one child element, which the selector of the last step must match, goes into that step's list, made when the parent lacks it; `after="sel"` or `before="sel"` (what stands between brackets, one of the two) places it, else it goes to the end |

## Errors and warnings

- **A malformed patch drops the reference**, as any bad override does, and nothing is applied: an unknown `patch-*` element, no or a malformed `at-path`, a `patch-set` that sets nothing, sets a field in both spellings or holds a patch element, a `patch-remove` with content or another attribute, a `patch-add` with another attribute, both anchors, no selector at the end, not exactly one element or an element its selector does not match.
- **A target that is not there is a warning**, because the usual cause is a node file that changed and its instances should survive that: the patch is skipped. So is a `patch-add` whose parent is missing, whose list holds the key already or whose `field` is no single list there; a missing anchor adds at the end. A `patch-set` of the `ref` of a node is ignored with a warning too: the node is expanded already. A load and `InstantiateNode` log it, `content_validate` reports a `Warning`, and the cook fails on it.

## Nesting

A `<node ref>` is a reference wherever a node stands: in a scene's `<nodes>`, in the `<children>` of a node (an inline one, one of a node file), as the item of a node-level `patch-add` into such a list and among what a node-level `patch-set` writes into one. A `node` element anywhere else is data, and a node file's own `<node>` is no reference (`CheckNodeFileRoot`).

- **Order:** the file's `<node>` is copied, the references in its `<children>` are expanded (with the overrides written there), then the overrides of this reference apply; what a patch brings is expanded before the next patch, which may name what is inside. So the inner file applies first, then the outer one, then the scene.
- **Chain** (`NodeFileChain`): the node files whose content is being expanded. A reference written in the file F, in its children or in its overrides, names none of its chain, F included. One written in a scene's text, in a patch of an instance of F too, may name F: a text ends, only files can loop.
- **Limits**, against hostile content: `kMaxNodeNestingDepth` files open one inside the other, and `kMaxNestedNodeReferences` references taken up from node files in one call, usable or not.
- **A nested reference that cannot be used** (for what drops a top-level one, a cycle, a limit) goes alone: one error that names it and the node file it is written in; the instance around it stays. A `patch-add` item that is such is not added.
- `ExpandNodeReference` keeps the warnings of the reference's own text apart from what the node files bring (`NestedNodeFindings`): a writer judges its text by the former. `skippedWrites` there names those of them that lose a value (a skipped `patch-set` or `patch-add`), for a caller that must lose none. `ExpandChildReferences` expands below a node that is no reference.

## The diff

`AppendNodeOverrideDiff` compares three trees: the **normal form** (what `XmlSerializer` writes) of what the file loads as and of the live object, and the file's own element. The two normal forms say what differs; the file's element says which paths exist, since a file may leave defaults out or spell a field another way. A path only leads through elements the file has: else the field is written whole one level up.

- **Baseline** of `BuildNodeReference`: the node file expanded without overrides, the instances it nests included, and read with `DeserializeNode`, so both sides go through one serializer and compare whatever spelling the file uses. An attribute of `kNodeOverrideAttributes` is written only when it differs.
- **Walked:** lists and maps, and an object held by value or pointer whose class is registered (`TypeRegistry`; a pointee by its `type`). Everything else is replaced whole: a value type such as a colour or a quaternion is not registered, and a mix of two sources of it would be no value of its own. So is what a hand-written accessor writes (`ValueShape::Leaf`).
- **List keys:** `type` for items named `component`, `key` for a map, else the first of `name`, `id`, `key`. Every item of all three trees needs it, non-empty, unique in its list and free of `[`, `]`, `=`, and the file has to hold every item its load gives.
- A list with no such key, whose kept items changed their order, or whose new item has a key the file already holds (an item its load drops) is replaced whole. Items of one key and another `type` / `index` are a remove and an add.
- One list gives its removes, then the changes of kept items, then the adds in live order, each placed `after` the item before it (the first `before` the next kept one) unless it goes to the end.
- `NodeOverrideDepth::WholeFields` walks nothing: the fallback of a writer whose deep result does not load as the object.

## Components and child nodes

`AppendNodeTreeDiff` compares a node with its file item by item and never replaces a list of either whole; what cannot be said item by item makes the writer keep no reference.

- **Components** pair by type: a `<component>` override of a kept one of the node itself, patches under `children[..]` for one of a child, `patch-remove` and `patch-add` (the new element with its defaults left out) for the others. Refused: kept ones in another order.
- **Several of a type** on either side (`IComponent::AllowsSeveral()`: scripts) pair by type and `script`, and a path names one as `components[script=<file>]`, for a change on the node itself too, since a `<component type>` override means the first. Refused, since no path says it: those of one `script` that are several and differ; a changed, removed or added one whose `script` is empty.
- **Child nodes** pair by `name`, to any depth, and what differs below a kept one are patches under `children[Name]`: its own fields (`layer`, those of a subclass), its components, its children. Another `type` or node file (`sourceRef`) under one name, and a rename, are a remove and an add. Refused: lists that differ and whose names do not tell their items apart; kept ones in another order.
- **Instances below:** the file is compared as it expands, so a change inside an instance it nests is patches like any other, and the link stays the file's. A new child is written as `AppendChildNodeElement` writes it, an instance as `<node ref name>`. A kept instance whose difference no patch can say is removed and added that way, so the reference around it is not given up.
- Generated nodes are on neither side. Which fields a component saves is asked of the live one at the same place on both sides (`IComponent::IsFieldSaved`).

