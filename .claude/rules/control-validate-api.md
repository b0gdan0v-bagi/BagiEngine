---
paths:
  - "src/Modules/BECore/Widgets/Content*"
  - "src/Modules/BECore/Scene/SceneValidate*"
  - "src/Modules/BECore/Scene/SceneDetachedRead*"
  - "src/Modules/BECore/Scene/SceneRoundTrip*"
  - "src/Modules/BECore/Cook/DocumentCook*"
  - "src/Widgets/ConfigEditor/ConfigDocumentAccess*"
  - "tests/BECore/ContentValidate*"
---

# `content_validate`: a check of content as a whole

`RegisterContentValidateControl` (`BECore/Widgets/ContentValidateControl.h`, registered by `CoreManager`). The module and its rules: `src/Modules/BECore/Control/CLAUDE.md`.

It reads and **writes nothing** (of the running program only what a save and a `doc_*` operation make again changes: the scene's list of nodes to write and what a document takes in from its changed file; a canvas is laid out for the check and given back), is quiet (`control-activity.md`) and interns no client text. A request may run in the program that plays the content, so a check never wires a second copy of a scene (`OnAttached` of an app's component would act on the running app) and never deserializes a second object of a config of the program (factory elements run `Initialize`).

| Method | Params | Result |
|--------|--------|--------|
| `content_validate` | `{document?, project?, cook?}` (a document id; booleans, default false) | `{checked, document, errors, findings, ok, truncated, warnings}` |

Without `document` it checks the **active scene**, in both run modes; with it that open document ("A document"), in the Editor mode; with `project` the whole project ("A project"). The answer's `document` is the id of what was checked (`scene:<name>` for the active scene, `project`), `checked` how many scenes and documents were looked at (1 for a single check). `ok` is `errors == 0`. `findings` keeps the first `ContentFindingLimits::kMaxFindings` (once the limit is reached an error takes the place of the last kept warning, so warnings never hide errors); `errors` and `warnings` count all of them and `truncated` says that some are left out.

A **finding** is `{component, document, field, id, kind, message, node, severity}`: `document` is the id of the scene or document it stands in in the answer of a `project` check and empty in every other; `node` a scene node path with `id` its runtime id (0 for none), `component` a type name, `field` a property path below the component (the element's name in a `Layout` finding, which a name need not make unique); an empty string where nothing applies. `message` is for a person and no part of the protocol; that of a finding of a component with an instance label (`IComponent::GetInstanceLabel()`, a script) starts with its type and label, with its index too when the node holds several of the class.

| `kind` | What | `severity` |
|--------|------|------------|
| `Reference` | A sprite name, a font family, a config, a file or a node file that a field names and that is not there; a node or component reference (`ObjectRef.h`, hard or soft) that names nothing, an id written twice in one scope; a gap of the string table | `Error`; a node or component reference of a node file checked on its own and a gap of the strings `Warning` |
| `Read` | A part of SceneConfig, of a node file or of a screen file that does not load: a content version the program does not read, a value or a type the reader refuses (`Error`), a key it does not know; a patch of a `<node ref>` that is skipped or placed elsewhere (`Scene/Overrides/CLAUDE.md`) | `Error`, an unknown key and a patch `Warning` |
| `Dropped` | A `<node ref>` of the scene's element that cannot be used: the live scene lacks the node, a save keeps the line. A nested one, below a node of the element or in a node file: what loads lacks that nested node | `Error` |
| `SaveNote` | A note a save would write now. A save that would be refused ("Saving" of `control-scene-api.md`: a reference that did not load and cannot be kept, a scene built without what a limit cuts) is `Error`, and so is an authored node of a scene under a generated one, which is not saved; an instance written inline, the lost link of a nested one and an element rewritten whole (of a scene or a node file) are `Warning` | both |
| `Layout` | A finding of `UILayoutValidator` for an authored canvas, measured for a target and not for the window ("What is checked in a scene"): its kind, rect and the target in the message, a small touch target with its measured side and `minTouchSize`, the named state for one that needs it (`ui-states.md`, "Validated"). `MissingRegion` is `Warning` (an app publishes regions while it runs) | `Error`, `MissingRegion` `Warning` |
| `RoundTrip` | What a load of the form a save writes would not give back ("The round trip"); a save of a node file or a screen that would fail | `Error` |
| `Cook` | With `cook`: what the cook finds in that form ("The cook") | `Error` |
| `Component` | What a component says is wrong with where it stands (`IComponent::ReportProblems`, `Scene/ComponentProblems.h`) | as the component says |
| `Unchecked` | What the check had to leave out, and why: no config manager (no file is read), no `TextureLibrary` (no sprite name is looked up), no text settings (no font family is looked up), a cooked or missing SceneConfig, a node too deep to be written as JSON and compared, the layout of a screen or of a node file's canvas, the round trip and the cook of a config, the cook of the sprite library, what a node file nests when there is no file system | `Warning` |

| Code | When |
|------|------|
| `no_scene` | Without `document`: there is no active scene |
| `invalid_params` | A param but `document`, `project` and `cook`, a `cook` or a `project` that is no boolean, a `document` that is no string, `project` with `document` |
| `not_editor`, `unknown_document`, `not_editable`, `no_scene` | With `document`: as the `doc_*` methods answer them (`control-document-api.md`, "Codes") |
| `unsupported_kind` | As there, and for a document of a kind that has no check |

## A document

`ContentDocument::Validate` checks a document as it is, **unsaved edits included**, and keeps them.

- **`scene`:** the check below, the one of the call without `document`.
- **`nodeFile` and `uiDocument`:** what is read is the text a save would leave in the file (the normal form a document keeps holds nothing a load drops or does not know). A save that would fail is a `RoundTrip` error, and the current form is read instead; an element a save would rewrite is a `SaveNote` warning.
- **A node file:** read detached, the node files it nests expanded: a nested reference that cannot be used is `Dropped` and a patch of one that is skipped a `Read` warning (`node` empty; without a file system one `Unchecked` warning, and no cook); what the reader refuses or does not know (`node` empty, the place in the message); references, instances, canvas screens and component problems of its nodes (a node or component reference that names nothing in the file alone is only a warning, since a scene that holds an instance may have the id), `node` the path below the file's node (empty for that node) and `id` 0; with `cook` the cook of the file (`CookNodeDocument`). It is in no scene, so no canvas is laid out: one `Unchecked` warning when there is one. No round trip.
- **A screen:** what does not load and the broken references, `field` the property path in the screen; one `Unchecked` warning, since a layout is that of a canvas: validate a scene that holds one. A screen is not cooked, so `cook` adds nothing.
- **A material:** what does not read, a shader that no layer has or that does not build (`field` `shader`) and a texture or sprite that is not there are errors; a name the shader does not have is a `Dropped` warning. `cook` adds nothing.
- **A config** (`ValidateConfigSession`): the references of the objects the config's session holds, the root's and those of every list element, disabled ones too; `field` is the path `doc_get` takes (`sinks[0].minLevel`); the reasons of the check of the root's type (`ConfigCheck`, the ones that refuse `doc_save`) are `SaveNote` errors with `field` empty. One `Unchecked` warning for the rest: a round trip or a cook would read new objects of a config of the running program, whose elements run `Initialize`; `<exe> --cook` cooks it in a process of its own. A config edited as text is `not_editable`.
- **A config read as a shape** (`XmlShapeDocument`: `config:UIStrings`, `config:TextConfig`, `config:project`): the reasons that refuse `doc_save` are `SaveNote` errors; the warnings of its shape are `Reference` warnings, `field` the path `doc_get` takes, and refuse nothing. `config:UIStrings` warns of every gap over all its languages (`UI/UIStringGaps.h`), at the string that lacks forms or at the language that lacks a key.
- **`library:sprites`:** every sprite of the `TextureLibrary` the program holds, which is what the panel edits, whose texture file, or the file a packed sprite came from (`sprites[i].atlas.source.texturePath`), is not there or is a path of this machine. With `cook`, one `Unchecked` warning.

## A project (`project: true`)

`ContentProjectCheck` merges one check per scene and per document: the active scene's own check is that of "What is checked in a scene", `cook` goes with it as it does singly.

- **Scenes:** every loaded scene (`SceneManager::GetScenes()`), the inactive ones too, by `ValidateSceneContent`; `scene:<name>`. Without a list of scenes (a program that gives none) the active scene alone.
- **Documents**, in the Editor mode only: every node file, screen and material that `doc_list` lists, as `document` checks it. A file is opened to be read, and one that was not open before the call is **closed** again (`ContentDocuments::Close`), so the `open` flags of `doc_list` and `editor_state` are the same after the call; a document that was open keeps its edits, which are checked, and stays open. A material's resource stays in the cache, loaded as its file reads. A file that cannot be opened or read is one `Read` error at its id; the call goes on. In the Play mode the documents are left out with one `Unchecked` warning.
- **The merge:** `errors` and `warnings` count the findings of every scene and document; `findings` keeps the errors first and then the warnings (each in the order they were checked), up to the limit. An `Unchecked` finding that several documents say the same (no `TextureLibrary`, "a canvas is laid out for a scene") is kept and counted once.
- **A call checks everything on the main thread**: a large project stalls a frame.

## What is checked in a scene

- **The file** (the scene's `<scene>` in the cached SceneConfig, after its content version; none of that name: nothing): its fields and every element of `<nodes>` (a load makes a node of any of them) are read into detached objects (`SceneDetachedRead.h`). A finding of it has `id` 0 and in `node` the name of the file's node, `[n]` for the n-th namesake, empty for the scene's own fields and for a dropped reference of `<nodes>` (a dropped nested one has the node that holds it); the place below the node is in the message. An unknown component or child type is looked for in the XML, because the reader says nothing about it: a load makes a plain component or node in its place, which a save writes.
- **The save:** `WriteSceneToConfig` runs on a copy of the cached document; its notes are the findings, at the live node. A line it keeps because it did not load has no note (`Dropped` names it). What it wrote, those lines left out, is then checked as "The round trip" and "The cook" say; a refused write leaves nothing to check.
- **Layout:** each authored canvas is laid out for a target that no window changes, checked, and given back as it was (`UICanvasComponent::ProbeLayout`). A `Screen` canvas is measured at its `referenceWidth` x `referenceHeight`, a `SceneView` or `World` one at the scene's default view (not the variant that is active), or at its reference size when the scene has no view size; a reference size that is not positive counts as a canvas's default one. Pixel density, display scale and user scale are 1, there is no safe area, and transitions stand at their end. `ui_tree` and the editor's overlays show the live window, so their findings can differ. The regions are those a running app published, in the units of the live shape, so a finding about an element in a region can be off.
- **Nodes** of the live scene, for what follows: the authored ones; a generated node and everything below it is left out.
- **References of a reflected object** (`ContentReferences.h`), at any depth: compounds, lists, maps, optionals and the objects behind pointer lists (canvas elements and their components, a particle effect), hidden fields included.
  - A `PoolString` under `drawer(sprite)` (`kSpriteDrawerName`) must be a sprite of the `TextureLibrary`, and the texture file of that sprite must exist.
  - A `PoolString` under `drawer(fontFamily)` (`kFontFamilyDrawerName`: `UITextComponent`, `UITextFieldComponent`, `TextComponent`) must be a family of the `families` table of `TextConfig.xml`, by the one rule a draw uses (`TextSettings::ResolveFontPath` says it is `known`); a `font` path beside an unknown family does not hide it.
  - A `PoolString` under `drawer(config)` (`kConfigDrawerName`: `BindingsComponent::_document`) must be a config of the config manager (`ConfigManager::HasConfig`).
  - A `PoolString` or `String` under `asset(<Kind>)` must name a file of the config manager's `FileSystem`; `config/X.xml` is there as the cooked `config/X.bin` too, and `asset(Node)` takes a reference as `<node ref>` writes it (the reflection generator takes neither `Node` nor `Config` on a field yet: only a visit written by hand names them). **A path of this machine is an error even when its file exists** (an absolute path, a drive or a UNC one on every platform: the loaders refuse one outside the content, and one inside it loads on this machine only); the message says the way out, `asset_import`. The same for the texture file of a sprite (`drawer(sprite)`).
  - An asset reference (`AssetRef<T>`, `SoftAssetRef<T>`) must name a file, by the rules of `asset(<Kind>)`. Nothing is loaded.
  - An empty value is no reference (an empty family is the default family).
- **Node and component references** (`FindReferenceProblems`, `Scene/CLAUDE.md`, "Object references") are looked up in the live tree, so unsaved edits count. A soft one is reported like a hard one; `field` is the property path, and an id written twice stands at the second node with `field` `refId` or `instanceId`.
- **Components:** a field the component does not save (`IComponent::IsFieldSaved`) is left out of the references. Each, a disabled one too, is asked for its problems; in a node file the nodes have their parents but nothing is attached.
- **Instances:** the node file of a node with a `sourceRef` must load.
- **Canvas screens:** a `source` that is a `.ui.xml` is read from the file; its findings stand at the canvas's node, component and `source`, the place inside the file in the message. A `.ui.html` is only checked to exist.

## The round trip (`SceneRoundTrip.h`)

The copy a save wrote is turned into the text of a file, parsed again and read into detached objects, then compared with the live scene: a wired second copy would run an app's `OnAttached`.

- Compared: the fields of the scene, then the authored nodes in their order, node by node down the tree, each by its `scene_snapshot` entry (`control-scene-api.md`, "Snapshots") without `id` and `sourceRef`.
- A difference stands at the deepest place that has it: `node` and `id` of the live node, `component` the type name, `field` the property path; no `component` for a field of a node, no `node` for one of the scene. A missing or an extra node, component or list item is one finding at itself (`only the saved form has ...` for an extra one, with `id` 0 for a node).
- Lists of one length are matched place by place. Of different lengths, nodes match by name, components by type and canvas elements by type and name. Values of different `type` are not compared further.
- A read error of the saved form is a finding too, unless the check of the file reported the same one at the same node: a save keeps most of what a file says wrong.
- The XML merge of the file's layout is not repeated: it verifies itself at a real save.

## The cook (`Cook/DocumentCook.h`)

With `cook: true` the `<scene>` of the saved form is cooked in memory (`CookSceneElement`): the content version, the references, the fields of the scene and each node, read as errors whatever `--strict-config` says. An unknown key or a patch without a target, warnings of a load, therefore fail here as they fail `<exe> --cook`. The other scenes of the file and the root of the document are not cooked.

## Not checked

- In a project check: the sprite library and the configs (the library belongs to a panel; a config has no check of references of its own).
- Canvas variants and their overrides: a property visit does not reach them (`VisitSealedList`).
- Names built in code, and elements or components an app adds at run time to a canvas.
- A reference in a field with neither attribute that is no `ObjectRef.h` type.
- A node or component reference in a screen file (`.ui.xml`): it has no node to look from.
- An asset reference in a field of a `SceneNode` subclass itself: only those of components.
