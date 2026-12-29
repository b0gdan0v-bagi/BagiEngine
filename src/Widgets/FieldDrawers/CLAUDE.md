# Field drawers: an editor for a field, by its type or by name

A field drawer draws one reflected value in place of the generic editor. One registry serves everything that draws through `ImGuiPropertyVisitor`: the component inspector of the Scene Editor, the typed config view and the `PanelField` / `PanelFields` of a panel asset. The remote editor walks a schema and the config view's text mode guesses no type, so neither uses it. The controls a custom component inspector (`RegisterComponentInspector`) draws itself get none; the fields it does not name are the visitor's and get theirs.

## The registry

`FieldDrawers.h` is the contract. A drawer is chosen for a value in this order: the one for the field's `drawer` attribute **and** the value's type, then the one of the type, then the generic editor. A name nothing is registered under changes nothing. At each step a registered drawer wins over a built-in one.

- The dispatch offers a drawer of a type for reflected enums and compounds only (`IPropertyVisitor::VisitCustom`). A number, a `bool`, a `PoolString` and a `String` (any text field arrives as a `String`) take a named drawer only. A container takes none: its elements do, under the attributes of the container's field.
- The type is exact: a drawer of `Color` does not draw a `UIColor`.
- The inspector does around a drawer what it does around its own widgets (`ImGuiPropertyVisitor.h`): the default mark, the touch mark, the help tooltip, `readonly`, the undo step. A drawer writes the value, answers whether it changed it, and keeps no reference to it. A tooltip of a drawer's own item opens as usual and the field's text is appended to it.

## Built-in drawers

A file per kind with one `Add...FieldDrawers` function (`BuiltInFieldDrawers.h`), which `FieldDrawers.cpp` calls on the first lookup: a static initializer in a file nothing refers to is dropped by the linker.

| Type | Editor |
|------|--------|
| `Color`, `UIColor` | a swatch that opens a picker, and the four channels. A value is written only when a channel changes, so nothing drifts. A `UIColor` shows its theme token, and an edit drops it (`UIColor::VisitProperties`) |
| `Vec2`, `Vec3`, `Rect`, `Vec2d`, `Vec3d` | one row of `DrawNumber`, over `double` for the twins (the axis tint, the name drag, the field's `range` and `step`), each number under its own id `##<id>_<name>` |
| `UIAnchor` | a combo whose popup is the anchor grid, with the cells that have a shorthand. It writes the field alone: the apply that keeps the element where it is is the "Rect" inspector's |
| `PoolString`, `drawer(sprite)` | the sprite picker, then the name as free text (a sprite may not be in the library yet); a `readonly` field has the text alone |
| `PoolString` and `String`, `drawer(node)` | the node picker over the **active** scene, then the name as free text (a node may be made at run time); a `readonly` field, or no active scene, has the text alone |

The grid is one widget, `DrawAnchorGrid` (`AnchorGrid.h`), which the "Rect" inspector draws with all of `UIAnchorPresets`.

`Vec4`, `Quat` and the double `Vec4d`, `Quatd`, `Mat4d` have no drawer: the generic editor shows their numbers.

A `VisitProperties` that hands a `Color` or a `Vec2` to `PropVisit::Visit` gets the drawer; one that opens the compound itself does not.

## Pickers

`AssetPicker.h` is the contract of every picker: `DrawAssetPicker` (the content files of one `AssetKind`) and `DrawSpritePicker` (the `TextureLibrary`), each a button with its popup, for a drawer, a custom inspector or a panel slot. `ContinueFieldAfterPicker` puts a text field behind the button. A field marked `asset(<Kind>)` is no drawer's: `ImGuiPropertyVisitor` draws its text field and drop target and the picker before them.

- **A node reference is the node's name alone**, no path and no id: the code that reads it takes the first node of that name, depth first, and `DrawNodePicker` (`NodePicker.h`) says when a name has no node or several. It walks the tree while its list or tooltip is drawn and keeps no node.
- **A `NodeRef` or `ComponentRef<T>` field is no drawer's** and needs no `drawer(node)`: it names one node by id (`src/Modules/BECore/Scene/CLAUDE.md`, "Object references"), so `ImGuiPropertyVisitor` draws it with `DrawNodeReferencePicker`, and the pick goes through the scene history, which gives the node its id. A new field that names a node should be a reference; the name field is for a name read by name.
- `PickerParts.h` is what every picker is made of (the button with its popup, the search box, the name field of a drawer). A picked name is applied at once, a typed one when committed (`src/Widgets/SceneEditor/CLAUDE.md`, "Typed names").
- **Files are listed** into an `AssetCatalog` when a popup opens and on its Rescan, never per frame; a Rescan also tries the failed textures again. The sprite list follows the library by itself (`LibraryListKey`).
- **Only a row in view loads a texture** (the list is clipped).
- **Who owns the textures.** One picker session per ImGui context, made at the first popup or preview and held through two context hooks. A frame that starts releases the list whose popup the frame before did not draw (closed, or its field gone) and the preview nobody hovered; the context's shutdown releases the rest. So no handle outlives the editor's `ImGuiWidget`, which dies before the renderer, and nothing else may keep one: a handle in a drawer's closure would live in a static list and be released after the renderer.
- A texture the resource cache has dropped dies with its last handle, so `SpriteTextureCache` waits for the GPU before it lets such a handle go.

## What the property visitor draws

What stands around `ImGuiPropertyVisitor`'s widgets beyond the attribute list of `.claude/rules/reflection-module.md`; the attribute decisions are in `FieldPresentation`, which needs no ImGui.

- **Attributes.** A value is constrained when the user edits it, not when it is shown: one loaded outside the range stays until touched. An edit is clamped to `range` and snapped to multiples of `step` (from `min` with a range); a drag with no range moves by `step` per pixel. A `readonly` compound can be opened, its children are disabled; the `tooltip` shows on a disabled field too. An `asset` field takes a dragged content file and holds its virtual path, and has a picker button before it: no drop while disabled, no button when `readonly`.
- **References** (`Reflection/ObjectRef.h`). One to an asset is a text field with the picker and the drop target of its kind. One to a node or a component is, with a `ReferenceHost`, a node picker, the raw text and a line that says which node it names, or that it names none, with a button that clears it; without a host it is the text alone.
- **Containers** (the hooks of `IPropertyVisitor`; the dispatch applies what they ask after the list, never the visitor). A sequence or a map is a tree node `name (size)`, with an `x` after each element and a `+` after the last, disabled when the `ListInfo` does not allow it. A map with text keys has a key field before its `+`, disabled while the field is empty; an integer key takes the first unused one. An `Optional` has a checkbox in front of its value, a `Variant` a combo of its alternatives by index with the active one under `value`. A `Value<T>` field says what it is in a dim line and, with the `ValueContextRegistry` provider `inspector`, has a node `Explain`, computed only while open. `range` and `step` of a container reach its numeric elements, and `readonly` disables the elements, buttons, checkbox and combo, not the opening.
- **Marks.** A top-level field that a control client changed gets its flash and "changed: <client>" once drawn (a change inside a compound or a list marks the top-level field), and an edit removes the mark. One that differs from a baseline gets `DrawDefaultMark`; a click of its arrow changes nothing during the walk and is answered by `ResetRequest()`. A field that draws nothing has no mark.
- **Names.** Inside a `ScopedNamesOnLeft` a tree node keeps its name on itself.

## An app's drawer

Register from a static initializer or at start-up, under `#if BE_WITH_EDITOR` (the folder is not built without the editor), in a module that links `RuntimeModule`:

```cpp
const bool _registeredStars = [] {
    RegisterFieldDrawer<int32_t>("stars", [](const FieldDrawerContext& context, int32_t& value) {
        char label[64];
        WriteFieldLabel(label, context);
        return ImGui::SliderInt(label, &value, 0, 3);
    });
    return true;
}();
```

The field asks for it with `BE_FIELD_ATTRS(drawer(stars))`; a module below `RuntimeModule` can only do that, and gets the drawer the program registered. The translation unit must be linked in: a file of a static library that holds nothing but the initializer needs `WHOLE_ARCHIVE` (an app's module has it).

- `WriteFieldLabel` makes the label the QA helpers find a field by; `WritePickerButtonId` the id of a picker button before it. In the Scene Editor's cards the label shows nothing and the inspector has drawn the name on the left before the drawer runs (`AreNamesOnLeft`), so a drawer writes no name of its own there.
- The frame must not allocate once settled: labels on the stack, anything composed kept until its key moves.
