# What the agent can change in your files

Your agent is connected to the editor ([Connect your coding agent](agent-setup.md)). This page shows what it can do to the files of an app other than a scene: a screen, a node file, the strings, the fonts, the logger, the sprite list. It does not edit them as text. It opens each file as a **document**, changes a part of it, and the editor keeps the change as a step you can see and take back.

You do not need an agent to follow along. A Python script makes the same calls the agent makes, so you see what each one answers and what lands in the file. The calls are the ones named in [The control API from Python](control-api.md); the agent reaches them as tools.

## What you need

- The demo built once ([Run the demo](run-the-demo.md)).
- The example folder `docs/guide/examples/agent-edits-files/`. It is laid out like an app's content: a screen under `assets/ui/`, a node file and the strings under `config/`. The script copies it to a temporary folder and starts the editor over that copy, so every save lands in the copy and the repository stays as it is.

The screen is two elements and a comment:

<!-- source: docs/guide/examples/agent-edits-files/assets/ui/panel.ui.xml -->
```xml
<ui>
  <elements>
    <element type="UIElement" name="Panel" anchor="Center" width="360" height="200" color="30,36,60,255" cornerRadius="12">
      <children>
        <!-- the title stays as written -->
        <element type="UIElement" name="Title" anchor="Top" y="16" width="320" height="40">
...
        <element type="UIElement" name="Hint" anchor="Bottom" y="-16" width="320" height="32">
```

## Step 1: start the editor on a copy

The app starts headless in the editor mode. `content_overlay` is the folder that every save goes to, and it has to lie outside every git work tree.

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
        for part in ("config", "assets"):
            shutil.copytree(EXAMPLE / part, folder / part)
        session.launch(exe=str(exe), editor=True, content_overlay=str(folder))
        assert session.call("status")["runMode"] == "Editor", "the app has to run as the editor"
```

A file is a document once it is opened: `doc_open` takes its path in the project and answers an id such as `uiDocument:assets/ui/panel.ui.xml`. Every other call names the document by that id.

## Step 2: add an element to a screen

`doc_list_insert` adds an element to a list. `path` ends at the list (here the children of the panel), `type` is the class of the new element, and `value` holds its fields as a file would write them.

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    added = session.call(
        "doc_list_insert",
        {
            "document": SCREEN,
            "path": PANEL_CHILDREN,
            "type": "UIElement",
            "value": {
                "name": "Ok",
                "anchor": "Bottom",
                "y": "-60",
                "width": "120",
                "height": "36",
                "components": [{"type": "UITextComponent", "text": "OK"}],
            },
        },
    )
    print("insert:", added)
    assert (added["at"], added["size"]) == (2, 3)
```

The answer says where the element went (`at`) and how long the list is now (`size`). Nothing is on disk yet: the document is marked unsaved.

## Step 3: replace a part, and take a step back

`doc_set` changes one leaf, such as a number or a text. `doc_put` replaces what the path names, whole: a field that is an object, a list, or an element. Here it replaces the list of components of the new element. A put is read strictly and all at once. A value with a key the class does not have is refused and nothing changes; a value equal to what is there is no step at all.

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    components = {"document": SCREEN, "path": PANEL_CHILDREN + "[2].components", "value": [{"type": "UITextComponent", "text": "Done"}]}
    assert session.call("doc_put", components)["changed"]
    assert session.call("doc_put", components)["changed"] is False, "the same value is no step"
    text_path = {"document": SCREEN, "path": PANEL_CHILDREN + "[2].components[0].text"}
    assert session.call("doc_get", text_path)["value"] == "Done"
    steps = session.call("history", {"document": SCREEN})["steps"]
    print("history:", [step["label"] for step in steps])
    assert len(steps) == 2
```

The history has two steps, each with the name of the client that made it. `undo` takes the last one back, and the text is `OK` again:

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    session.call("undo", {"document": SCREEN})
    assert session.call("doc_get", text_path)["value"] == "OK"
```

The refusals are part of the contract. A put the class does not accept leaves no step and no mark. The `variants` of a screen are the one part that takes no write; the answer says to edit the file:

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    wrong = refused(session, "doc_put", {"document": SCREEN, "path": PANEL_CHILDREN + "[2]", "value": {"name": "Ok", "nonsense": 1}})
    print("put refused:", wrong.code, wrong)
    assert wrong.code == "invalid_params"
    assert session.call("history", {"document": SCREEN})["position"] == 1

    # The variants of a screen are the one part that takes no write
    variants = refused(session, "doc_put", {"document": SCREEN, "path": "variants", "value": []})
    print("variants refused:", variants.code)
    assert variants.code == "not_editable"
```

## Step 4: save, and what the file keeps

`doc_save` writes the document. A screen is patched in place, not written again whole: the new element goes where the list says, and the comment, the attributes you wrote and the elements around it stay.

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    session.call("doc_save", {"document": SCREEN})
    text = (folder / SCREEN_FILE).read_text(encoding="utf-8")
    assert 'name="Ok"' in text, "the new element is in the file"
    assert "<!-- the title stays as written -->" in text, "the comments of the file stay"
    assert text.index('name="Title"') < text.index('name="Hint"') < text.index('name="Ok"')
```

The new element is written with every field the engine knows, so it is longer than one you would write by hand:

<!-- illustration: the new element as the save wrote it into the copy of the screen; the long attribute lists are cut -->
```xml
<element enabled="true" type="UIElement" name="Ok" layout="Anchor" anchor="Bottom" y="-60" width="120" height="36" color="0,0,0,0" ...>
  <children />
  <components>
    <component enabled="true" type="UITextComponent" text="OK" font="" ... />
  </components>
</element>
```

The elements you wrote may get a space before `/>`: the writer prints them its own way. Their words and order stay.

## Step 5: strings, a font face, a logger sink, a sprite

The same two calls work on the files the engine reads as configs. A list that holds objects takes one element per call; where a list holds elements of several classes (the sinks of the logger), `type` picks the class.

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    session.call("doc_list_insert", {"document": STRINGS, "path": "languages[0].strings", "value": {"key": "panel.cancel", "text": "Cancel"}})
    session.call("doc_list_insert", {"document": STRINGS, "path": "languages[1].strings", "value": {"key": "panel.cancel", "text": "Отмена"}})

    # A font face of a family, a sink of the logger (the type picks the class), a sprite
    session.call("doc_list_insert", {"document": TEXT, "path": "families[0].faces", "value": {"weight": 600, "path": "assets/fonts/PT_Sans-Web-Bold.ttf"}})
    sink = session.call("doc_list_insert", {"document": LOGGER, "path": "sinks", "type": "FileSink", "value": {"filename": "agent.log", "minLevel": "Warning"}})
    print("sink:", sink)
    assert sink["size"] == 5
    sprite = {"name": "Spark", "texturePath": "assets/textures/demo_atlas.png", "srcRect": {"x": 0, "y": 0, "w": 32, "h": 32}}
    session.call("doc_list_insert", {"document": LIBRARY, "path": "sprites", "value": sprite})
```

The editor knows which documents have unsaved changes (`editor_state`), and the agent saves each by its id. When the four are saved nothing is left unsaved:

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    unsaved = {row["id"] for row in session.call("editor_state")["documents"] if row["dirty"]}
    print("unsaved:", sorted(unsaved))
    assert {STRINGS, TEXT, LOGGER, LIBRARY} <= unsaved
    for document in (STRINGS, TEXT, LOGGER, LIBRARY):
        session.call("doc_save", {"document": document})
    assert not session.call("editor_state")["anyDirty"]
```

Strings and the font list are read when the app starts, so the running app keeps what it had until you stop and play it again.

## Step 6: add a component to a node file

A node file is a node that many places share ([A prefab and its overrides](prefab.md)). Without `component`, the lists of the node itself are the target: its `components` take a class, and its `children` take a new plain child. With `component`, a path names a field of one component, and `doc_put` replaces that field whole.

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    added = session.call("doc_list_insert", {"document": NODE, "path": "components", "type": "AudioSourceComponent"})
    print("component:", added)
    assert (added["at"], added["size"]) == (4, 5)
    # With `component` a field of one component is replaced whole
    session.call("doc_put", {"document": NODE, "component": "QuadRendererComponent", "path": "color", "value": {"r": 200, "g": 110, "b": 40, "a": 255}})
    assert refused(session, "doc_list_insert", {"document": NODE, "path": "components", "type": "NoSuchComponent"}).code == "unknown_type"
    session.call("doc_save", {"document": NODE})
```

A class that does not exist is refused with `unknown_type`, and the file keeps every other component as it was written:

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
    assert 'type="AudioSourceComponent"' in text
    assert '<color r="200" g="110" b="40" a="255"' in text
    assert 'text="Badge"' in text, "the other components stay as written"
```

## What is never a document call

A scene is not edited this way, even the open one. The call is refused and the answer names the tools of the scene:

<!-- source: docs/guide/scripts/edit_files_as_documents.py -->
```python
        active = next(row["id"] for row in session.call("doc_list", {"kind": "scene"})["documents"] if row["open"])
        scene = refused(session, "doc_put", {"document": active, "path": "x", "value": 1})
        print("scene refused:", scene)
        assert "scene_put" in str(scene)
```

## Which way each file is edited

Not every file is edited the same way. In plain words:

| File | The way |
|------|---------|
| A screen (`.ui.xml`), a node file, a material | Its own document: a part of it can be put, added or taken out, and the save patches the file in place. A material has no list: its parameters and textures are items by name, and `doc_put` of a `null` takes one out. |
| `TextConfig.xml`, `UIStrings.xml`, `project.xml` | A declared shape: the attributes, the elements and the lists the engine knows. The save keeps the comments of the file. |
| The logger, the application and audio configs, the window config, the particle presets, a bindings document | A reflected type: the fields of a C++ class. A save writes the edited element again, so the comments of the file do not stay. |
| The sprite list (`TextureLibrary.xml`) | Its own document: the sprites are added, taken out and put. |
| A scene | `scene_put`, `scene_list_insert` and `scene_list_remove`, not the document calls. |
| `UIConfig.xml`, `UIThemes.xml`, the editor's own panel files, built `.bin` files, shaders | Only as text. An app does not give an agent a document for them; the agent edits the file or asks you. |

`doc_list` lists what can be opened. `scope` is `app` for the files of an app and `editor` for the editor's own configs; by default both are listed.

## See it, undo it, save it

- **See it.** The Activity panel shows each step an agent made under the name of its client (`mcp` for an agent connected as in [Connect your coding agent](agent-setup.md)), as it shows yours.
- **Undo it.** The agent calls `undo` with the id of the document and the last step of that document is taken back. The editor's own undo reaches the scene's steps, a config panel's and a node file's, not a screen's or a material's. A step is one call: one insert, one put.
- **Decide on it.** The editor lists what an agent changed in cards with **Keep** and **Revert**, a screen's and a material's changes too ([The editor](editor.md#what-an-agent-changed)).
- **Save it.** A change is in memory until `doc_save`. The editor marks a document unsaved while it differs from the file, and a change of the file on disk between an edit and a save drops the edit instead of overwriting the file.

## What the agent never does here

- It does not edit a scene as a document: scenes are `scene_*`.
- It does not write outside the project: a path outside it is refused.
- It does not make a file without saying so: `doc_open` opens an existing one. Only `create` makes a new screen, material, node file, bindings document, strings file or other config, and never over a file that is there. `doc_list` with `creatable` lists each kind of file, with how one is made or why it cannot be.
- It does not touch what a document refuses: the `variants` of a screen, a field the class marks read-only, the versions in `project.xml`.
- It does not restart the running app. A saved screen or node file shows at once in the editor and in a development build; strings and fonts are read again only when the app starts.

## Run it

<!-- command -->
```bash
python3 docs/guide/scripts/edit_files_as_documents.py build/macos-debug/bin/BagiDemo --cleanup
```

It prints each answer and ends silently when every claim held. Without `--cleanup` it leaves the temporary folder and prints its path, so you can read the files the saves wrote.

## What you did

You saw an agent's edits as documents: an element added to a screen, a string, a font face, a sink and a sprite added to their lists, a component added to a node file, a refused put that left nothing behind, and a step taken back. Each was one step you can undo, written into the file with its comments kept where the file is patched in place.

Next: [Review an agent's work](review-agent-work.md).
