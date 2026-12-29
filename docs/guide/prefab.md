# A prefab and its overrides

You will write a node once, put three copies of it in a scene, change what is different about each, and then change the original and watch all three follow. Then you will give one copy a part of its own and take a part from another. In the editor you will see what a copy overrides, take that back, and change the original while the editor is open. You will save and see that the file keeps only what differs. Last, you will put a prefab inside a prefab. The files this page starts from are the example folder `docs/guide/examples/prefab/`, so you can open them next to it.

You need the build from [Run the demo](run-the-demo.md) and the habit of the overlay folder from [Your first scene](first-scene.md). No C++ is written here: a prefab is data.

## What a prefab is here

If you know Unity or Godot, you are looking for a prefab or a packed scene. The engine has the same thing under another name: a **node file**. It is a node kept in a file of its own, and a scene refers to it by name with `<node ref="nodes/Badge"/>`. No file or doc of the engine says "prefab", so this page uses the word for the idea and "node file" for the thing.

Why use one:

- You write the node once. Change the file and every instance in every scene follows.
- An instance says only what differs from the file, so a scene with fifty badges is fifty short lines, not fifty copies of the same components.

## Copy the example and run it

The example is a folder laid out like an app's content. Copy it into a folder of your own and give that folder to the demo:

<!-- command -->
```bash
mkdir -p $HOME/bagi-prefab
cp -r docs/guide/examples/prefab/config $HOME/bagi-prefab/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-prefab
```

![Three bars on a dark background, one under another: two blue ones labelled One and Two and an orange one labelled Three](img/prefab.png)

(The picture is taken with `python3 tools/docs/guide_shots.py --only prefab`.) Three bars, one under another. Two are blue, the third is orange, and each has its own word. They are three instances of one file.

## The prefab file

The file is `docs/guide/examples/prefab/config/nodes/Badge.xml`, and in an app it is `nodes/Badge.xml` inside `config/`. It holds one node, written as you would write it inside a scene:

<!-- source: docs/guide/examples/prefab/config/nodes/Badge.xml -->
```xml
<?xml version="1.0"?>
<node contentVersion="9" name="Badge">
  <components>
    <component type="TransformComponent" x="0" y="0" />
    <component type="RectComponent" width="220" height="44" />
    <component type="QuadRendererComponent">
      <color r="70" g="110" b="190" a="255" />
    </component>
    <component type="TextComponent" text="Badge" fontSize="32" align="Center" wrap="false">
      <color r="255" g="255" b="255" a="255" />
    </component>
  </components>
</node>
```

From `docs/guide/examples/prefab/config/nodes/Badge.xml`. It is a bar of 220 by 44 units: a blue quad and a white word on it, centred. The components are the ones of the first scene. The file carries `contentVersion` like every content file, and a tool of `tools/migrate/` keeps it current when the format changes.

## Three instances in the scene

The scene, `config/SceneConfig.xml`, has the `Sky` of the first scene and three instances:

<!-- source: docs/guide/examples/prefab/config/SceneConfig.xml -->
```xml
<node ref="nodes/Badge" name="BadgeOne">
  <components>
    <component type="TransformComponent" x="100" y="100" />
    <component type="TextComponent" text="One" />
  </components>
</node>
<node ref="nodes/Badge" name="BadgeTwo">
  <components>
    <component type="TransformComponent" x="100" y="180" />
    <component type="TextComponent" text="Two" />
  </components>
</node>
<node ref="nodes/Badge" name="BadgeThree">
  <components>
    <component type="TransformComponent" x="100" y="260" />
    <component type="TextComponent" text="Three" />
    <component type="QuadRendererComponent">
      <color r="200" g="110" b="40" a="255" />
    </component>
  </components>
</node>
```

From `docs/guide/examples/prefab/config/SceneConfig.xml`.

`ref` is the file's name without `config/` and without `.xml`. Everything the instance writes is an **override**, and the rules are short:

- `name` and `layer` on the instance replace the file's. The example gives each instance a `name` of its own, so the three can be told apart.
- A `<component type="...">` is merged into the file's component of that type (the first of them, for the scripts below). An attribute you write replaces the file's value (or adds one the file did not have). Every attribute you leave out stays as the file has it: the three bars are 220 units wide, with a font of 32, because no instance says otherwise.
- A part written as child elements, such as `<color .../>`, replaces the file's whole, not field by field. The third bar gives all four numbers of its colour for that reason. A list written this way replaces the whole list too.
- To change one item of a list, to reach a field deep inside, or to add or remove a component or a child node, an instance writes a patch (below).
- A node file may hold `<children>`: every instance gets them, each placed from the instance's corner, so what the instance writes into its `TransformComponent` moves, turns and stretches them with it. A child may be a `<node ref>` itself ([A prefab inside a prefab](#a-prefab-inside-a-prefab)).

A `<component>` changes only a component the file has, and that is checked. Say in `BadgeOne` that it overrides a component the file does not have, for example swap its `TextComponent` line for `<component type="SpriteRendererComponent" spriteId="DemoGem" />`, and run. The log says:

<!-- illustration: the error the engine writes for an override of a component the node file lacks; the time of day is whenever you run it -->
```text
[Error] [12:00:00.000] Config 'SceneConfig': scene 'DemoScene': node reference 'nodes/Badge': node file has no component 'SpriteRendererComponent'
```

The engine does not stop. It drops the **whole** instance, so `BadgeOne` is gone, and loads the rest: the sky and the other two bars stay. The same happens for a repeated component, an unknown attribute on the reference, a patch that is written wrong and a node file it cannot find. Put the line back and the bar returns.

## Change the prefab, and all three follow

In your copy open `$HOME/bagi-prefab/config/nodes/Badge.xml` and change the quad's colour to a green:

<!-- illustration: the edit in the copy of Badge.xml; the line is the quad's colour, the numbers are any colour you like -->
```xml
<color r="60" g="160" b="90" a="255" />
```

Run the demo again. `BadgeOne` and `BadgeTwo` are green now, with their words and places unchanged, and `BadgeThree` is still orange: it overrides the colour, so the file's colour never reaches it. You edited one file and two bars changed. With the editor open you do not even need the second run ([below](#change-the-node-file-while-the-editor-is-open)).

## Patches: add a part, take a part away

A patch is an element that edits what the node file holds. There are three:

- `patch-set` writes attributes and child elements onto the element it points at.
- `patch-remove` takes that element away.
- `patch-add` puts the one element it holds into a list. `after="..."` or `before="..."` names a neighbour; without them it goes to the end.

`at-path` says where. `components[type=TextComponent]` is the item of the list `components` whose `type` is `TextComponent`. `children[Dot]` is the item of `children` whose `name` is `Dot`. A dot goes one level down. A patch written right inside `<node ref>` starts at the node.

A node may hold several `ScriptComponent`s, and then the `type` does not tell them apart: name one by its file, `components[script=...]`, written as the node file writes it. So an instance of a node file that walks and has health can change the speed of the walk and take the health away:

<!-- illustration: two patches inside a `<node ref>` whose node file holds two scripts; no file of the repository holds them -->
```xml
<patch-set at-path="components[script=assets/scripts/walk.luau]">
  <values><item name="speed" type="number" value="200" /></values>
</patch-set>
<patch-remove at-path="components[script=assets/scripts/health.luau]" />
```

`components[type=ScriptComponent]`, like a `<component type="ScriptComponent">`, means the first of them.

Give `BadgeOne` in your copy of `SceneConfig.xml` a child node of its own, a small yellow square. Write this inside its `<node ref>`, after `</components>`:

<!-- illustration: an edit in the copy of SceneConfig.xml, inside BadgeOne; no file of the repository holds it -->
```xml
<patch-add at-path="children[Dot]">
  <node name="Dot">
    <components>
      <component type="TransformComponent" x="230" y="10" />
      <component type="RectComponent" width="24" height="24" />
      <component type="QuadRendererComponent">
        <color r="230" g="200" b="60" a="255" />
      </component>
    </components>
  </node>
</patch-add>
```

Take the blue bar from `BadgeTwo` in the same place of its `<node ref>`:

<!-- illustration: an edit in the copy of SceneConfig.xml, inside BadgeTwo; no file of the repository holds it -->
```xml
<patch-remove at-path="components[type=QuadRendererComponent]" />
```

Run the demo. A yellow square stands beside `One`, and `Two` is a word with no bar behind it. The node file did not change, so `BadgeThree` is as before.

A patch can also stand inside a `<component>`. Its path then starts at the component. This is how one element deep inside a UI screen is changed while the rest of the screen stays the file's:

<!-- illustration: an override for a node file with a UI canvas, where an element `Title` sits inside an element `Plate`; the example folder has no canvas -->
```xml
<component type="UICanvasComponent">
  <patch-set at-path="elements[Plate].children[Title]" opacity="0.5" />
</component>
```

### A patch that no longer fits

A node file changes over time, and a patch may point at something that is gone. Add this to `BadgeTwo`, which has no `SpriteRendererComponent`:

<!-- illustration: a patch whose target the node file lacks, written into the copy -->
```xml
<patch-remove at-path="components[type=SpriteRendererComponent]" />
```

<!-- illustration: the warning the engine writes for that patch; the time of day is whenever you run it -->
```text
[Warning] [12:00:00.000] Config 'SceneConfig': scene 'DemoScene': node reference 'nodes/Badge': 'patch-remove' at 'components[type=SpriteRendererComponent]': the target is not there; skipped
```

This is a warning, and the instance stays: only that patch is skipped. A patch that is written wrong is different. Write `path` where `at-path` belongs, and the whole instance is dropped, as above:

<!-- illustration: the error the engine writes for a patch without `at-path`; the time of day is whenever you run it -->
```text
[Error] [12:00:00.000] Config 'SceneConfig': scene 'DemoScene': node reference 'nodes/Badge': 'patch-remove' has no 'at-path'
```

## See what an instance overrides

Take a fresh copy of the example, so that your earlier edits are gone, and start the editor on it:

<!-- command -->
```bash
cp -r docs/guide/examples/prefab/config $HOME/bagi-prefab/
```

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog --editor --content-overlay=$HOME/bagi-prefab
```

Press the **Scene** tab at the left edge to open the Scene Editor, open `Root` in its hierarchy and select `BadgeThree`. The inspector stands under the hierarchy. Above the cards of the components is a section, `Prefab overrides`. It names the node file and has a row for everything this badge says differently:

<!-- illustration: the lines of the section for `BadgeThree` of the example, each row after its revert button -->
```text
Node file: nodes/Badge
name
TransformComponent.x
TransformComponent.y
QuadRendererComponent.color
TextComponent.text
```

These are the overrides you read in the scene file above, one row per field. A component, a child node or an item of a list that the instance added or removed is a row too. A node that comes from no node file has no section.

The cards mark the same fields. Open the card of `QuadRendererComponent`: a coloured bar and a small arrow stand left of `color`. Rest the pointer on the arrow:

<!-- illustration: the tooltip of the arrow beside `color` of `BadgeThree` -->
```text
Revert to the prefab: r=70, g=110, b=190, a=255
```

On a component the node file has, the bar means "differs from the node file". On a component it does not have, such as one you added to this badge, and on any node that is no instance, the bar means what it means everywhere in the inspector, "differs from the default", and it has another colour.

## Take an override back

Press the arrow. `Three` turns blue, the colour of the file, and the row leaves the list. The button of a row in the section does the same, and it also takes back what has no field to stand beside, such as an added component. This is a change of the scene like any other: undo (`Ctrl+Z`, `Cmd+Z` on a Mac) brings the orange back. It comes back as a difference only, not as an edit of yours, so to write it into the file you change the value once more.

`Revert all`, under the rows, takes back everything the node overrides at once. `Three` jumps to the corner of the scene, turns blue and says `Badge`. Only its name stays, because that is what the scene calls it. One undo brings it all back.

A locked node shows the section greyed out. While the app plays there is no section: what the nodes hold then is the app's, and `Stop` throws it away.

## Make an override the prefab's own

Sometimes the override is what you wanted all along: the colour of `Three` should be the colour of every badge. Reverting would throw it away. Apply writes it into the node file instead. Only what you edited can be applied, and the orange of `Three` comes from the scene file, so its button is grey as it stands. Change the colour of the quad in its card a little, so that the edit is yours. Then press the second button of the row `QuadRendererComponent.color`, the one with the arrow that points up. A toast says what was written:

<!-- illustration: the toast of an apply; the file is the one the instance comes from -->
```text
Applied 1 to nodes/Badge
```

`Badge.xml` now holds the colour you set, `One` and `Two` take it, and `Three` has no row for the colour any more, because it no longer differs from its file. Everything else `Three` overrides stays as it was. The file keeps its look: the editor changes the one value and leaves your comments and the order of the lines alone. Like a change of the file by hand, an apply makes the other instances anew and may make the editor forget the undo steps of the scene. The file is written at once and is not a step of the scene, so `Ctrl+Z` does not take it back; [Take an apply back](#take-an-apply-back) does.

Two more places apply more than one row:

- The menu of a card (the three dots) has `Apply to prefab`. It writes what you edited on that component, also a component you added, which goes into the file as a new component.
- `Apply all`, beside `Revert all`, writes what you edited on this node and on everything below it.

The button of a row and these two take only what you edited, in the inspector, with the gizmo or through the control API. A value the scene file gave `Three` is not an edit: the button of a row stays grey until you edit that field, and `Apply all` until you edit any field of `Three` or below it. The reason is that a component may write its own fields while the editor is open, as a chess piece sets its position, and a click must not copy that into the prefab. A field you took back with the arrow is not an edit any more either, even after an undo, and neither is one you changed and then undid. What was left out is in the toast, with the first two reasons and how many more there are.

### Add and remove things

The same buttons write what you added or removed. Add a `ClickableComponent` to `BadgeOne` with `Add Component`, and its row, `ClickableComponent added`, gets a button of its own; rest the pointer on it to read what it writes: `Insert the component into nodes/Badge`. Press it and the component is in `Badge.xml`, so all three badges have it. The same holds for a component you removed, a child node you added or removed, and the elements and parts of a UI canvas. A thing you removed is taken out of the file and out of every instance that did not override it. Something that a component or a script added in code, not you in the editor, stays grey: its tooltip says `Written by code, not edited`.

Two things cannot be applied yet, and the toast says so: what lies below an instance that the node file itself nests (that is an override of the nested `<node ref>`, so apply it in the nested file), and the elements of a canvas that loads its `source` from a file (they belong to that file). If you changed the node file in its own window and did not save, the apply saves those changes too, and the toast says so. While the app plays there is no section and nothing to apply.

### Take an apply back

An apply is not a step of the scene, so `Ctrl+Z` does not take it back. The section has `Undo last apply` for it, beside `Apply all`, also when the node has no overrides left. Rest the pointer on it to see the file and the count it will take back. Press it: the node file is what it was before, the instances follow it again, and the badge you applied from has its override back, with the value you gave it, so you can apply it again or revert it. What you did to that badge since the apply stays: it then keeps everything it has, the applied values among it, as overrides of the old file. If you deleted it, bring it back with `Ctrl+Z` first; until then the button refuses. The editor keeps the last eight applies, and each press takes back the latest one. If someone changed the node file since (a save of its window, an undo in it, an edit on disk), the undo refuses with a toast and changes nothing; take the file back by hand then.

## Change the node file while the editor is open

Leave the editor open. In your copy open `$HOME/bagi-prefab/config/nodes/Badge.xml`, make the quad's colour the green from above, and save the file. In a moment `One` and `Two` turn green. `Three` stays orange. The log says:

<!-- illustration: the line the engine writes when it takes a changed node file into the open scene; the time of day is whenever you do it -->
```text
[Info] [12:00:00.000] Node files: 2 instance(s) made anew from changed files
```

The editor built `BadgeOne` and `BadgeTwo` again from the new file and put on each what it overrides. `BadgeThree` is left as it is: the new file with its override gives exactly what it already holds. This does not mark the scene unsaved, since a save would write your scene file as it is, and what was unsaved before stays unsaved. But the editor forgets the undo steps of the scene: an old step could point at a place in a list that holds something else now.

You can also save the file while the app plays: the badges follow, and after Stop the scene is as it was before Play, with the new file in it. A node file that does not load is reported in the log, and its instances keep what they have.

An instance that cannot take a change, because something it overrides has no place in the new file, keeps all it has. Delete the `<component type="QuadRendererComponent">` element from `Badge.xml`, all three of its lines, and save the file. `One` and `Two` lose their bars. `Three` overrides the colour of a quad that the file no longer has, so it keeps its orange bar, and the log says why:

<!-- illustration: the warning the engine writes for an instance that cannot take the change; the time of day is whenever you do it -->
```text
[Warning] [12:00:00.000] Node files: scene 'DemoScene': instance 'BadgeThree' of 'nodes/Badge' keeps its values: what it overrides does not apply to the new node files: node file has no component 'QuadRendererComponent'
```

This time the scene is marked unsaved, because your scene file no longer says what `BadgeThree` holds. The next save of the scene writes what `BadgeThree` has beyond the new file, here a `patch-add` of its quad (patches are above).

Put the three lines back and save the file. `One` and `Two` get their bars again. `BadgeThree` keeps what it has once more, because the file now brings a quad where the badge brings one of its own:

<!-- illustration: the warning the engine writes for an instance whose own quad the node file gets back; the time of day is whenever you do it -->
```text
[Warning] [12:00:00.000] Node files: scene 'DemoScene': instance 'BadgeThree' of 'nodes/Badge' keeps its values: the new node files have no place for what it overrides: 'patch-add' at 'components[type=QuadRendererComponent]': the list holds 'QuadRendererComponent' already; skipped
```

Nothing of the badge is lost: the next save writes the orange as an override of the file's quad again.

A file that does not load, one you saved half written for instance, changes nothing. The instances stay as they are, and the log names the file and what is wrong with it:

<!-- illustration: the two lines the engine writes for a node file cut in half; the folder and the time of day are yours -->
```text
[Error] [12:00:00.000] [ConfigManager] ReloadConfig: failed to reload 'Badge' from /home/you/bagi-prefab/config/nodes/Badge.xml
[Warning] [12:00:00.000] Node file 'nodes/Badge' no longer loads, so the scenes keep what they have of it: the node file does not parse: Start-end tags mismatch
```

While the app plays, nothing is swapped under it: the instances take the changed file when you press `Stop`. An app started without `--editor` keeps the instances it loaded until you start it again.

## Save writes only what differs

Close the editor, take a fresh copy once more and start it again:

<!-- command -->
```bash
cp -r docs/guide/examples/prefab/config $HOME/bagi-prefab/
```

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog --editor --content-overlay=$HOME/bagi-prefab
```

Select `BadgeOne`, change `x` of its `TransformComponent` in the inspector, and press `Save`. The editor edits the scene in the copy: an instance stays a `<node ref>`, and its overrides take what now differs from the node file. The file's components are not written into the scene.

The block below was not made in the editor's window. It is from a run that made three changes through the control API: `x` of `BadgeOne` to 300 and the font size of `BadgeTwo` to 40 (`scene_set`), and a new `ClipRectComponent` on `BadgeThree` (`scene_add_component`). Then it saved with `scene_save`. That call runs the same writer as the `Save` button. After it:

<!-- command -->
```bash
diff -r docs/guide/examples/prefab/config $HOME/bagi-prefab/config
```

<!-- illustration: the output of that diff after the three changes and one save; the paths are the ones of the run -->
```text
diff -r docs/guide/examples/prefab/config/SceneConfig.xml $HOME/bagi-prefab/config/SceneConfig.xml
17c17
<             <component type="TransformComponent" x="100" y="100" />
---
>             <component type="TransformComponent" x="300" y="100" />
24c24
<             <component type="TextComponent" text="Two" />
---
>             <component type="TextComponent" text="Two" fontSize="40" />
34a35,37
>           <patch-add at-path="components[type=ClipRectComponent]">
>             <component type="ClipRectComponent" />
>           </patch-add>
```

Read it from the top:

- `nodes/Badge.xml` is not in the output: it is the same. Save writes the scene file here. The one thing the editor's `Save` writes into a node file is a changed rectangle of a UI element, when the instance is the only one of its file and stands inside no other instance.
- Lines 17 and 24 are the first two changes. `BadgeOne` now overrides `x` with 300; `BadgeTwo` got a `fontSize` override and nothing else.
- The last three lines are the third. A component the file lacks became a `patch-add`, and `BadgeThree` is still a `<node ref>`.
- Nothing else is in the output. The sky keeps its `x="0" y="0"`, although both are the default, and the third bar keeps its components in the order you saw above. Save edits what is in the file, as in [Run the demo](run-the-demo.md).

Some components set up what they show while the scene is drawn, such as which element of a UI screen is visible. The editor draws your scene while you edit it, so you see such a value, but nobody typed it: Save leaves it out of the file, and `Prefab overrides` has no row for it. A value that a component sets at any other time is saved like an edit of yours. An app run without `--editor` is different: its `scene_save` writes what the objects hold.

Save writes the smallest override it can say: an attribute, a `patch-set` on one item deep inside, a `patch-add` or a `patch-remove` for a component or a child node. It edits the patches already in a scene file where they stand, so their order and your comments stay.

Some changes no override can say. Such an instance is written out in full instead, with a warning in the log: for example one whose child nodes you put in another order. The same happens when child nodes or components that differ cannot be told apart, by name or by type. The data is kept, but the link to the file is not, so a later change of the file no longer reaches it. Instances inside it are judged on their own and stay `<node ref>`s where they can.

## A prefab inside a prefab

A `<node ref>` is a reference wherever a node stands, so a node file can be built from other node files. Start again with a folder of its own:

<!-- command -->
```bash
mkdir -p $HOME/bagi-nested
cp -r docs/guide/examples/prefab/config $HOME/bagi-nested/
```

Write a second node file, `$HOME/bagi-nested/config/nodes/Pair.xml`. It holds two badges:

<!-- illustration: a new file in the copy; the example folder holds only Badge.xml -->
```xml
<?xml version="1.0"?>
<node contentVersion="9" name="Pair">
  <components>
    <component type="TransformComponent" x="0" y="0" />
  </components>
  <children>
    <node ref="nodes/Badge" name="Upper">
      <components>
        <component type="TextComponent" text="Upper" />
      </components>
    </node>
    <node ref="nodes/Badge" name="Lower">
      <components>
        <component type="TransformComponent" x="0" y="60" />
        <component type="TextComponent" text="Lower" />
      </components>
    </node>
  </children>
</node>
```

Give each reference a `name`, so that a patch can point at it. Then add an instance of the pair to `$HOME/bagi-nested/config/SceneConfig.xml`, after `BadgeThree`:

<!-- illustration: an edit in the copy of SceneConfig.xml; no file of the repository holds it -->
```xml
<node ref="nodes/Pair" name="PairOne">
  <components>
    <component type="TransformComponent" x="500" y="100" />
  </components>
  <patch-set at-path="children[Lower].components[type=TextComponent]" text="Mine" />
</node>
```

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-nested
```

Two more bars stand to the right of the first three. They say `Upper` and `Mine`. The scene reached the lower badge of the pair with a patch through `children[Lower]`.

Overrides apply from the inside out. `Badge.xml` gives the word `Badge`. `Pair.xml` puts `Lower` over it and moves that badge down. The scene has the last word, `Mine`. What nobody overrides still comes from the innermost file: change the quad's colour in this copy of `Badge.xml`, and both bars of the pair change with `One` and `Two`.

### When a nested reference cannot be used

A node file must not lead back to itself, directly or through other files. Add `<node ref="nodes/Pair" name="Again" />` to the `<children>` of `Pair.xml` and run:

<!-- illustration: the error the engine writes for a node file that refers to itself; the time of day is whenever you run it -->
```text
[Error] [12:00:00.000] Config 'SceneConfig': scene 'DemoScene': node reference 'nodes/Pair': nested reference 'nodes/Pair' in node file 'nodes/Pair': the reference closes a cycle: nodes/Pair -> nodes/Pair
```

Only `Again` is dropped: `PairOne` and its two bars load. Take that line out, and now write `nodes/Gone` where the lower badge says `nodes/Badge`:

<!-- illustration: the lines the engine writes for a nested reference to a file that is not there; the time of day is whenever you run it -->
```text
[Error] [12:00:00.000] Config 'SceneConfig': scene 'DemoScene': node reference 'nodes/Pair': nested reference 'nodes/Gone' in node file 'nodes/Pair': the node file does not exist
[Warning] [12:00:00.000] Config 'SceneConfig': scene 'DemoScene': node reference 'nodes/Pair': 'patch-set' at 'children[Lower].components[type=TextComponent]': the target is not there; skipped
```

The error drops the lower badge alone. The warning follows from it: the scene's patch now points at nothing.

### What Save writes for it

Put `nodes/Badge` back and start the editor on the same folder:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --editor --catalog --content-overlay=$HOME/bagi-nested
```

The block below is again from a run through the control API: the font size of `PairOne/Upper` to 40 (`scene_set`), `BadgeThree` moved under `PairOne` (`scene_move_node`), then `scene_save`. In the saved scene `BadgeThree` has left the top level, and the pair reads:

<!-- illustration: the element of `PairOne` in the scene file after the two changes and one save -->
```xml
<node ref="nodes/Pair" name="PairOne">
  <components>
    <component type="TransformComponent" x="500" y="100" />
  </components>
  <patch-set at-path="children[Lower].components[type=TextComponent]" text="Mine" />
  <patch-set at-path="children[Upper].components[type=TextComponent]" fontSize="40" />
  <patch-add at-path="children[BadgeThree]">
    <node ref="nodes/Badge" name="BadgeThree">
      <components>
        <component type="TransformComponent" x="100" y="260" />
        <component type="QuadRendererComponent">
          <color r="200" g="110" b="40" a="255" />
        </component>
        <component type="TextComponent" text="Three" />
      </components>
    </node>
  </patch-add>
</node>
```

- The change inside the nested badge is a patch of the pair, through `children[Upper]`. `Pair.xml` is not written.
- `BadgeThree` is still a `<node ref>`, now inside a `patch-add`. A move keeps the numbers of a node, so its `x` and `y` count from the pair's corner now.
- A field that names a node still names it after a move: the hierarchy, `scene_move_node`, `scene_put` and a layout import write a new text in the same step, or refuse the move and name the node that holds the field.

Now take the scene as it was before that save, move `Lower` above `Upper` inside `PairOne` (`scene_move_node` with `index` 0) and save. No override can say that order, so the pair is written out in full, and the log says so:

<!-- illustration: the warning of that save; the time of day is whenever you run it -->
```text
[Warning] [12:00:00.000] Scene save: scene 'DemoScene': node 'PairOne': written inline, its child nodes changed their order
```

`PairOne` is a plain `<node>` in the saved scene, and its two children are still `<node ref="nodes/Badge">`.

## Make a prefab from what you built

You do not have to write the file first. Build the node in the scene, then right-click it in the hierarchy and choose **New Node File...**. A window asks for the name of the file; it starts with `nodes/` and the node's name, and you can change it. The name has letters, digits, `_` and `-`, with `/` between folders. **OK** stays off, with the reason under the field, when the name is taken or the node cannot become a file.

On **OK** the editor writes `config/nodes/<name>.xml` at once, into your content overlay or project folder when one is set, else into the top layer of `config`, with the node and everything below it, and puts an instance of that file where the node was. The instance is selected, and from then on it is an ordinary instance: change the file and it follows, change it in the scene and the change is an override.

References follow the node. A field elsewhere in the scene that names the node or a node below it, such as the focus of a camera, is written anew to name the new instance, which gets an `instanceId` for that: `door` becomes `1a2b3c4d`, and `handle` becomes `1a2b3c4d/handle`. **Undo** takes these back with the rest. When such a field cannot be written (its node is locked or was made at run time, or the text comes from another node file), nothing is replaced and no file is written, and the message names the node that holds the field.

The replacement is one step of the undo history. **Undo** gives you the original node back, with its children. The file stays on disk: the history holds changes to the scene, not files, and another scene may already use the file. Delete it yourself if you do not want it.

Some nodes cannot become a file, and the menu item says why: the root of the scene, a node the engine made at run time, a locked node, and a node that is an instance or lies inside one. An instance already has a file: change that file with **Apply to prefab**. A node whose children the file could not say as written is refused too, instead of being saved as something else.

The other way round, drag the node file from the Files panel onto the viewport: an instance is added to the scene, where the file places it. An agent does the same with the editor command `sceneEditor.addNodeFile` and a reference such as `nodes/Badge`.

## Where the file is found

The reference `nodes/Badge` is looked up as `nodes/Badge.xml` in the `config` folders of the content layers, from the top one down, and the first layer that has the file wins. Your overlay is the top layer, so your file wins over a file of the same name below it, the same way a scene file does. An app keeps its node files in a `nodes` folder of its own `config`.

A release build does not read these XML files at run time. The cook fills every `<node ref>` in, those of a scene and those inside a node file, and checks the file's version. So a mistake like the ones on this page, a patch that no longer fits, a cycle or a missing file among them, fails the cook and never reaches a player (`src/Modules/BECore/Cook/CLAUDE.md`).

## What you did

You wrote a node once, used it three times, and said only what differs: a place and a word each, and a colour for the third. You changed the file and saw the instances follow. You gave one instance a child node and took a component from another. You broke an override and saw the engine drop that one instance and keep going. In the editor you saw what an instance overrides, took it back and undid that, and watched the open scene take a changed node file. You saw Save write back only the differences. Then you built one node file from another and reached into it from the scene.

Next: [A tween and a timeline](tween-and-timeline.md), which move and fade a node like these bars.
