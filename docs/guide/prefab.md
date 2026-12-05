# A prefab and its overrides

You will write a node once, put three copies of it in a scene, change what is different about each, and then change the original and watch all three follow. Then you will give one copy a part of its own and take a part from another. You will save from the editor and see that the file keeps only what differs. Last, you will put a prefab inside a prefab. Every block below is an excerpt of the example folder `docs/guide/examples/prefab/`, so you can open its files next to this page.

You need the build from [Run the demo](run-the-demo.md) and the habit of the overlay folder from [Your first scene](first-scene.md). No C++ is written here: a prefab is data.

## What a prefab is here

If you know Unity or Godot, you are looking for a prefab or a packed scene. The engine has the same thing under another name: a **node file**. It is a node kept in a file of its own, and a scene refers to it by name with `<node ref="nodes/Badge"/>`. No file or doc of the engine says "prefab", so this page uses the word for the idea and "node file" for the thing.

Why use one:

- You write the node once. Change the file and every instance in every scene follows.
- An instance says only what differs from the file, so a scene with fifty badges is fifty short lines, not fifty copies of the same components.

## Copy the example and run it

The example is a folder laid out like a game's content. Copy it into a folder of your own and give that folder to the demo:

<!-- command -->
```bash
mkdir -p $HOME/bagi-prefab
cp -r docs/guide/examples/prefab/config $HOME/bagi-prefab/
build/macos-debug/bin/BagiDemo --content-overlay=$HOME/bagi-prefab
```

![Three bars on a dark background, one under another: two blue ones labelled One and Two and an orange one labelled Three](img/prefab.png)

(The picture is taken with `python3 tools/docs/guide_shots.py --only prefab`.) Three bars, one under another. Two are blue, the third is orange, and each has its own word. They are three instances of one file.

## The prefab file

The file is `docs/guide/examples/prefab/config/nodes/Badge.xml`, and in a game it is `nodes/Badge.xml` inside `config/`. It holds one node, written as you would write it inside a scene:

<!-- source: docs/guide/examples/prefab/config/nodes/Badge.xml -->
```xml
<?xml version="1.0"?>
<node contentVersion="8" name="Badge">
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
- A `<component type="...">` is merged into the file's component of that type. An attribute you write replaces the file's value (or adds one the file did not have). Every attribute you leave out stays as the file has it: the three bars are 220 units wide, with a font of 32, because no instance says otherwise.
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

Run the demo again. `BadgeOne` and `BadgeTwo` are green now, with their words and places unchanged, and `BadgeThree` is still orange: it overrides the colour, so the file's colour never reaches it. You edited one file and two bars changed.

## Patches: add a part, take a part away

A patch is an element that edits what the node file holds. There are three:

- `patch-set` writes attributes and child elements onto the element it points at.
- `patch-remove` takes that element away.
- `patch-add` puts the one element it holds into a list. `after="..."` or `before="..."` names a neighbour; without them it goes to the end.

`at-path` says where. `components[type=TextComponent]` is the item of the list `components` whose `type` is `TextComponent`. `children[Dot]` is the item of `children` whose `name` is `Dot`. A dot goes one level down. A patch written right inside `<node ref>` starts at the node.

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

## Save writes only what differs

Take a fresh copy of the example, so that your earlier edits are gone, and start the editor on it:

<!-- command -->
```bash
cp -r docs/guide/examples/prefab/config $HOME/bagi-prefab/
```

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --editor --content-overlay=$HOME/bagi-prefab
```

Open `Root` in the hierarchy of the Scene Editor tab. The three bars are there. Select `BadgeOne`, change `x` of its `TransformComponent` in the inspector, and press `Save`. The editor edits the scene in the copy: an instance stays a `<node ref>`, and its overrides take what now differs from the node file. The file's components are not written into the scene.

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
<node contentVersion="8" name="Pair">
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
build/macos-debug/bin/BagiDemo --content-overlay=$HOME/bagi-nested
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
build/macos-debug/bin/BagiDemo --editor --content-overlay=$HOME/bagi-nested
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

Now take the scene as it was before that save, move `Lower` above `Upper` inside `PairOne` (`scene_move_node` with `index` 0) and save. No override can say that order, so the pair is written out in full, and the log says so:

<!-- illustration: the warning of that save; the time of day is whenever you run it -->
```text
[Warning] [12:00:00.000] Scene save: scene 'DemoScene': node 'PairOne': written inline, its child nodes changed their order
```

`PairOne` is a plain `<node>` in the saved scene, and its two children are still `<node ref="nodes/Badge">`.

## Where the file is found

The reference `nodes/Badge` is looked up as `nodes/Badge.xml` in the `config` folders of the content layers, from the top one down, and the first layer that has the file wins. Your overlay is the top layer, so your file wins over a file of the same name below it, the same way a scene file does. A game keeps its node files in a `nodes` folder of its own `config`.

A release build does not read these XML files at run time. The cook fills every `<node ref>` in, those of a scene and those inside a node file, and checks the file's version. So a mistake like the ones on this page, a patch that no longer fits, a cycle or a missing file among them, fails the cook and never reaches a player (`src/Modules/BECore/Cook/CLAUDE.md`).

## What you did

You wrote a node once, used it three times, and said only what differs: a place and a word each, and a colour for the third. You changed the file and saw the instances follow. You gave one instance a child node and took a component from another. You broke an override and saw the engine drop that one instance and keep going, and you saw Save write back only the differences. Then you built one node file from another and reached into it from the scene.

Next: [A tween and a timeline](tween-and-timeline.md), which move and fade a node like these bars.
