---
paths:
  - "src/Modules/BECore/Widgets/Content*"
  - "src/Modules/BECore/Scene/SceneValidate*"
  - "src/Modules/BECore/Scene/SceneDetachedRead*"
  - "src/Modules/BECore/Scene/SceneRoundTrip*"
  - "src/Modules/BECore/Cook/DocumentCook*"
  - "tests/BECore/ContentValidate*"
---

# `content_validate`: a check of content as a whole

`RegisterContentValidateControl` (`BECore/Widgets/ContentValidateControl.h`, registered by `CoreManager`). The module and its rules: `src/Modules/BECore/Control/CLAUDE.md`.

It reads and **writes nothing** (of the running program only what a draw and a save make again changes: canvas layouts and the scene's list of nodes to write), is quiet (`control-activity.md`) and interns no client text. A request may run in the program that plays the content, so a check never wires a second copy of a scene (`OnAttached` of a game's component would act on the running game) and never deserializes a second object of a config of the program (factory elements run `Initialize`).

| Method | Params | Result |
|--------|--------|--------|
| `content_validate` | `{cook?}` (boolean, default false) | `{document, errors, findings, ok, truncated, warnings}` |

It checks the **active scene**, in both run modes; `document` is its id (`scene:<name>`). `ok` is `errors == 0`. `findings` keeps the first `ContentFindingLimits::kMaxFindings`; `errors` and `warnings` count all of them and `truncated` says that some are left out.

A **finding** is `{component, field, id, kind, message, node, severity}`: `node` a scene node path with `id` its runtime id (0 for none), `component` a type name, `field` a property path below the component (the element's name in a `Layout` finding, which a name need not make unique); an empty string where nothing applies. `message` is for a person and no part of the protocol.

| `kind` | What | `severity` |
|--------|------|------------|
| `Reference` | A sprite name, a file or a node file that a field names and that is not there | `Error` |
| `Read` | A part of SceneConfig or of a screen file that does not load: a content version the program does not read, a value or a type the reader refuses (`Error`), a key it does not know | `Error`, an unknown key `Warning` |
| `Dropped` | A `<node ref>` of the scene's element that cannot be used: the live scene lacks the node and a save removes the line | `Error` |
| `SaveNote` | A note a save of the scene would write now. An authored node under a generated one, which is not saved, is `Error`; an instance written inline, the lost link of a nested one and an element rewritten whole are `Warning` | both |
| `Layout` | A finding of `UILayoutValidator` for an authored canvas, its kind and rect in the message, with the options of `ui_tree`. `MissingRegion` is `Warning` (a game publishes regions while it runs) | `Error`, `MissingRegion` `Warning` |
| `RoundTrip` | What a load of the form a save writes would not give back ("The round trip") | `Error` |
| `Cook` | With `cook`: what the cook finds in that form ("The cook") | `Error` |
| `Unchecked` | What the check had to leave out, and why: no config manager (no file is read), no `TextureLibrary` (no sprite name is looked up), a cooked or missing SceneConfig, no output size to lay a canvas out for, a node too deep to be written as JSON and compared | `Warning` |

| Code | When |
|------|------|
| `no_scene` | There is no active scene |
| `invalid_params` | A param but `cook`, or a `cook` that is no boolean |

## What is checked

- **The file** (the scene's `<scene>` in the cached SceneConfig, after its content version; none of that name: nothing): its fields and every element of `<nodes>` (a load makes a node of any of them) are read into detached objects (`SceneDetachedRead.h`). A finding of it has `id` 0 and in `node` the name of the file's node, `[n]` for the n-th namesake, empty for the scene's own fields and for a `Dropped` one; the place below the node is in the message. An unknown component or child type is looked for in the XML, because the reader says nothing about it.
- **The save:** `WriteSceneToConfig` runs on a copy of the cached document; its notes are the findings, at the live node. What it wrote is then checked as "The round trip" and "The cook" say.
- **Layout:** each authored canvas is laid out first, for the size of its last layout, else of the scene's last draw, else the renderer's output.
- **Nodes** of the live scene, for what follows: the authored ones; a generated node and everything below it is left out.
- **References of a reflected object** (`ContentReferences.h`), at any depth: compounds, lists, maps, optionals and the objects behind pointer lists (canvas elements and their components, a particle effect), hidden fields included.
  - A `PoolString` under `drawer(sprite)` (`kSpriteDrawerName`) must be a sprite of the `TextureLibrary`, and the texture file of that sprite must exist.
  - A `PoolString` or `String` under `asset(<Kind>)` must name a file of the config manager's `FileSystem`; `config/X.xml` is there as the cooked `config/X.bin` too, and `asset(Node)` takes a reference as `<node ref>` writes it (the reflection generator takes neither `Node` nor `Config` on a field yet: only a visit written by hand names them).
  - An empty value is no reference.
- **Components:** a field the component does not save (`IComponent::IsFieldSaved`) is left out.
- **Instances:** the node file of a node with a `sourceRef` must load.
- **Canvas screens:** a `source` that is a `.ui.xml` is read from the file; its findings stand at the canvas's node, component and `source`, the place inside the file in the message. A `.ui.html` is only checked to exist.

## The round trip (`SceneRoundTrip.h`)

The copy a save wrote is turned into the text of a file, parsed again and read into detached objects, then compared with the live scene: a wired second copy would run a game's `OnAttached`.

- Compared: the fields of the scene, then the authored nodes in their order, node by node down the tree, each by its `scene_snapshot` entry (`control-scene-api.md`, "Snapshots") without `id` and `sourceRef`.
- A difference stands at the deepest place that has it: `node` and `id` of the live node, `component` the type name, `field` the property path; no `component` for a field of a node, no `node` for one of the scene. A missing or an extra node, component or list item is one finding at itself (`only the saved form has ...` for an extra one, with `id` 0 for a node).
- Lists of one length are matched place by place. Of different lengths, nodes match by name, components by type and canvas elements by type and name. Values of different `type` are not compared further.
- A read error of the saved form is a finding too, unless the check of the file reported the same one at the same node: a save keeps most of what a file says wrong.
- The XML merge of the file's layout is not repeated: it verifies itself at a real save.

## The cook (`Cook/DocumentCook.h`)

With `cook: true` the `<scene>` of the saved form is cooked in memory (`CookSceneElement`): the content version, the references, the fields of the scene and each node, read as errors whatever `--strict-config` says. An unknown key, which is a warning of a load, therefore fails here as it fails `<exe> --cook`. The other scenes of the file and the root of the document are not cooked.

## Not checked

- Canvas variants and their overrides: a property visit does not reach them (`VisitSealedList`).
- Names built in code, and elements or components a game adds at run time to a canvas.
- A reference in a field with neither attribute.
