# Models from an open Blender

The person has Blender open with its own MCP server beside this one, and names a model ("put the mushroom on the scene"). The Blender tools reach you under that server's names (get_scene_info, execute_blender_code, look, search_assets, import_asset); this server never calls Blender.

## Find the model
<!-- keywords: blender, model, mushroom, open blender, find a model, scene info, assets/models -->

Look in this order and use what you find (say so); never make a new model in Blender while one exists.

1. The open Blender scene, when the Blender tools are in the session: get_scene_info with its query, or read the object names of its answer. When it takes no query, run execute_blender_code that lists `bpy.data.objects` and `bpy.data.collections` whose name holds the person's word. The person's own work lies there, often in a collection made for the task. Use `look` to see it.
2. The app's models: `asset_list(kind="Model", name="mushroom")`.
3. Only on the person's word: a library (search_assets, then import_asset) or a generated model. Generating goes through the Generate panel's rows (`editor_commands(group="artgen")`, topic `limits`: a provider that charges is the person's to pick), not through the Blender server's generate_3d. A paid provider or credit only after the person names it and its cost. Never start one to answer "I found nothing" on your own.

Without the Blender tools only step 2 is there; when it finds nothing, ask the person.

## Export from Blender
<!-- keywords: export, glb, gltf, export settings, triangles, joints, blender export -->

The engine takes one `.glb` within limits. These are the art pipeline's settings.

- Select the objects of the model only, its `UCX_...` collision parts too. Never change the person's scene: decimate a duplicate (never a part) and remove it after.
- Keep within `triangleBudget` (Decimate on the duplicate), `maxJoints` bones, `influencesPerVertex` weights per vertex and `maxTextureSide`. No baking.
- Export with `bpy.ops.export_scene.gltf(filepath=<an absolute .glb in the system temp folder, not in the app>, use_selection=True, **settings["gltf"])`. First read the operator's properties (`bpy.ops.export_scene.gltf.get_rna_type().properties`); drop only a key this Blender lacks, and never change an enum value.

<!-- include: tools/artgen/model3d/export_settings.json -->

## Import and place
<!-- keywords: asset_import, place model, ModelRendererComponent, check model, glb check, scene -->

`asset_import(source=<that file>, name=<snake_case name>)` answers `path` (`assets/models/<name>.glb`). A taken name is `asset_exists`: pick another, or `replace=true`.

The check: when the answer has a `model` member (meshes, triangles, joints, `warnings`) the engine has read the file, so tell the person the warnings. When the tool list has `model_check`, run it on the exported file before the import. With neither, the engine refuses a bad file only when a scene loads it: after the scene write read `log_since(0, "error")` and `content_validate()`.

Then the scene: `scene_add_node`, `scene_add_component(type="ModelRendererComponent")`, `scene_set` its `model` to the answered `path`. Place and scale it with the `TransformComponent` of the node (read its fields with `describe_type` or `scene_get` of a node that has one). glTF is Y up and in metres: size it from the `world_bounding_box` the Blender tools report and put it on the ground. Look with `viewport_screenshot()`, run `content_validate()`, and save only when the person asks.

If a step fails, say which and stop; do not model another one.

## Publish a linked model
<!-- keywords: bagi_model, live link, linked, publish, update the model, reload -->

A `.blend` or a generator script you make for the app goes into the project's `sources/`, not into `assets/`.

A `.blend` the person linked to a model of the app needs no import: a publish replaces the app's `.glb`, and the editor reloads it by itself while it watches files (it does by default).

- Collision parts made by hand (mesh objects named `UCX_...`, one convex piece each) go with the model through an export and a publish. The engine never draws them.
- Before you export a model the app already has, run execute_blender_code that reads `bpy.context.scene.get("bagi_model")` and `bpy.context.scene.get("bagi_game")`. A value is the model this scene is linked to: check that it is the one the person means, in the app that is open. No value: the scene is not linked, so use the other recipes.
- To publish, set a `log_mark`, then run execute_blender_code that calls `sys.modules["bagi_blender_live"].publish()` and shows its answer. It exports the linked collection, else what is visible, has the engine read the file and only then replaces the app's. Nothing is decimated or scaled, and the new file has no levels of detail: make them again (`model_make_lods`).
- `ok` false: tell the person the `error`; the app's model is as it was. `ok` true: tell them the `warnings`, read the log with `log_since` and look with `viewport_screenshot()`.
- No `bagi_blender_live` in `sys.modules`: the live link is not installed in this Blender. Say so and let the person install it, as it changes their Blender (the engine's guide tells how, on its page about an animated 3D model). Do not write over the app's file yourself.
- Never link a scene and never turn on export on save (`bagi_live`) without the person's word.
