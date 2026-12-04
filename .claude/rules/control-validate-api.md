---
paths:
  - "src/Modules/BECore/Widgets/Content*"
  - "src/Modules/BECore/Scene/SceneValidate*"
  - "tests/BECore/ContentValidate*"
---

# `content_validate`: a check of content as a whole

`RegisterContentValidateControl` (`BECore/Widgets/ContentValidateControl.h`, registered by `CoreManager`). The module and its rules: `src/Modules/BECore/Control/CLAUDE.md`.

It reads and **writes nothing**, is quiet (`control-activity.md`) and interns no client text. A request may run in the program that plays the content, so a check never wires a second copy of a scene (`OnAttached` of a game's component would act on the running game) and never deserializes a second object of a config of the program (factory elements run `Initialize`).

| Method | Params | Result |
|--------|--------|--------|
| `content_validate` | none | `{document, errors, findings, ok, truncated, warnings}` |

It checks the **active scene**, in both run modes; `document` is its id (`scene:<name>`). `ok` is `errors == 0`. `findings` keeps the first `ContentFindingLimits::kMaxFindings`; `errors` and `warnings` count all of them and `truncated` says that some are left out.

A **finding** is `{component, field, id, kind, message, node, severity}`: `node` a scene node path with `id` its runtime id (0 for none), `component` a type name, `field` a property path below the component; an empty string where nothing applies. `message` is for a person and no part of the protocol.

| `kind` | What | `severity` |
|--------|------|------------|
| `Reference` | A sprite name, a file or a node file that a field names and that is not there | `Error` |
| `Read` | A part of a screen file that does not load, with its line | `Error` |
| `Unchecked` | What the check had to leave out, and why: no config manager (no file is read), no `TextureLibrary` (no sprite name is looked up) | `Warning` |

| Code | When |
|------|------|
| `no_scene` | There is no active scene |
| `invalid_params` | Any param |

## What is checked

- **Nodes:** the authored ones; a generated node and everything below it is left out.
- **References of a reflected object** (`ContentReferences.h`), at any depth: compounds, lists, maps, optionals and the objects behind pointer lists (canvas elements and their components, a particle effect), hidden fields included.
  - A `PoolString` under `drawer(sprite)` (`kSpriteDrawerName`) must be a sprite of the `TextureLibrary`, and the texture file of that sprite must exist.
  - A `PoolString` or `String` under `asset(<Kind>)` must name a file of the config manager's `FileSystem`; `config/X.xml` is there as the cooked `config/X.bin` too, and `asset(Node)` takes a reference as `<node ref>` writes it (the reflection generator takes neither `Node` nor `Config` on a field yet: only a visit written by hand names them).
  - An empty value is no reference.
- **Components:** a field the component does not save (`IComponent::IsFieldSaved`) is left out.
- **Instances:** the node file of a node with a `sourceRef` must load.
- **Canvas screens:** a `source` that is a `.ui.xml` is read from the file; its findings stand at the canvas's node, component and `source`, the place inside the file in the message. A `.ui.html` is only checked to exist.

## Not checked

- Canvas variants and their overrides: a property visit does not reach them (`VisitSealedList`).
- Names built in code, and elements or components a game adds at run time to a canvas.
- A reference in a field with neither attribute.
