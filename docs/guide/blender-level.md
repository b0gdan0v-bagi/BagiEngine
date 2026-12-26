# A level from Blender

You lay a level out in Blender from pieces that repeat. One command writes each piece once as a model and the places as a layout file. One call makes the layout into scene nodes. After you move things in Blender, you run both again.

## Lay out the level

A piece is one of two things. It becomes one `.glb`, however many times you place it.

- A collection that you place with a collection instance (Add, then Collection Instance). Use it for a piece made of several objects.
- The mesh of a mesh object. Copies made with Alt+D share the mesh, so they are the same piece. A copy made with Shift+D has a mesh of its own, so it is a piece of its own.

The script takes the name of the file from the collection or from the mesh data, not from the object. Name them as you want the files to be called.

A piece is exported at its own origin: the origin of the mesh object, or the instance offset of the collection. Set it where the piece should turn and stand.

Keep these in mind:

- Only what you see is exported. If the collection that holds the sources of your instances is visible, its objects are places of their own, so exclude it from the view layer.
- A place is found again by the name of its object. Rename an object and the next import makes a new node.
- Cameras and sun, point and spot lamps go into the layout. An area lamp does not, and neither does a lamp or a camera inside a piece's collection.
- A curve, a text or another object that is no mesh is not a piece. Convert it to a mesh.

## Say which program checks the files

The engine reads each exported file before it replaces anything in your app. Name a built program of your app, or the engine's `BagiStress`, in the file `local.json` in the folder `tools/artgen/` of the engine. The file is yours and is not in git.

<!-- illustration: a file of your machine, which is not in git -->
```json
{"engineProgram": "/path/to/BagiEngine/build/macos-debug/bin/BagiStress"}
```

## Export

Save the `.blend` and run, from the folder of the engine:

<!-- command -->
```bash
blender --background <your level>.blend --python tools/artgen/model3d/blender_level.py -- --app <your app>
```

`<your app>` is the folder that holds `assets/`. In an app repository the script is under `engine/tools/`. On a Mac, Blender is `/Applications/Blender.app/Contents/MacOS/Blender` when `blender` is not found.

It writes `assets/models/<piece>.glb` for each piece and `assets/layouts/<name>.glb`, named after your `.blend` (`--name` gives another name). Read the lines that start with `Bagi:`: they say what was left out and why.

A model file that is already there is not written again, because you may have published it by hand. Pass `--update-models` when you changed a piece.

## Import

The editor has no button for this. Ask your coding agent ([Connect your coding agent](agent-setup.md)) to import the layout, or send the call yourself ([The control API from Python](control-api.md)): `scene_import_layout` with `{"file": "assets/layouts/Hall.glb"}`, for a level saved as `Hall.blend`.

In the hierarchy of the Scene Editor (the **Scene** tab) you see a node `Hall` with your places under it, parents and names as in Blender. Each place has its model, and the camera and the lamps have their components. A scene draws with the first camera it has, so the camera of the layout is used only when the scene has none before it.

The answer lists what was skipped, for example a piece whose model is not there. Read it, then save the scene. One undo takes the whole import back.

## Import again

Move, add or re-parent pieces in Blender, export, and make the same call.

- A node with the same name moves to its new place and parent. Its transform, model, camera and light values are written from the file, over what you changed in the editor.
- What you added in the editor stays: other components, child nodes and every field the file does not give.
- Nothing is removed. A piece you deleted in Blender stays in the scene, and the answer lists it in `kept`. Remove it yourself if you want it gone.
- The node `Hall` is yours to move: the import never writes its transform.

## What does not come over

Materials, textures and animations come with the models, not with the layout. The world and its sky do not come over. A sun of strength 1 arrives as intensity 1, and a point or spot lamp of 100 W as about 8, so check the light by eye.
