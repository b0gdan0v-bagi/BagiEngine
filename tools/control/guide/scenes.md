# Scenes

## Open or make a scene
<!-- keywords: scene, new scene, open scene, switch scene, list scenes, scene.new, scene.open, unsaved -->

The editor shows one scene. `doc_list(kind="scene")` lists every scene of the app (`scene:<name>`, `open: false` for the others); `doc_get` of one that is not shown is `unknown_document`: switch first. Open the panel, then run a row: `editor_command(id="view.scenes")`, then `editor_command(id="scene.open", argument="Menu")` or `editor_command(id="scene.new", argument="Intro")`. A new scene has no nodes unless you set a template first (`editor_panel_set(id="Scenes", bind="scenes.templateRef", value="nodes/Hud")`: an instance of that node file is its first node), takes the view size of the open one and is written into `SceneConfig.xml` at once. A refused row (the app plays, the editor shows an attached program, an unknown or taken name) changes nothing; the panel's `error` says why.

## Unsaved edits
<!-- keywords: unsaved, save or discard, confirmOpen, scene.openSave, scene.openDiscard, switch scene, question -->

When the open scene has unsaved edits, the row asks first: `editor_panels(id="Scenes")` has `confirmOpen` true and `confirmText`. Answer with `scene.openSave` (writes it, then switches), `scene.openDiscard` (the edits are gone) or `scene.openCancel`. Save or Discard is the choice of whoever owns the edits: ask the person, unless the edits are yours.

## Delete a scene
<!-- keywords: delete scene, remove scene, scene.delete, scene.deleteConfirm, scene.deleteCancel, start scene -->

Ask the person before you delete a scene you did not make: there is no undo. With the Scenes panel open (`view.scenes`), `editor_command(id="scene.delete", argument="Intro")` asks first: `editor_panels(id="Scenes")` has `deleteOpen` true and `deleteText`. Then `scene.deleteConfirm` takes the scene out of the app and of `SceneConfig.xml`, and `scene.deleteCancel` keeps it. The open scene may be deleted: the start scene is shown after it, its unsaved edits are lost. Refused, with the reason in the panel's `error` and no change: the start scene, the only scene, an app that plays, an attached program. Bindings and scripts that name the scene are not rewritten.

## The size of the view and the camera
<!-- keywords: view, view size, resolution, window, camera, viewWidth, origin, HUD -->

`scene_tree` answers `view` `{width, height}`, the scene's size in scene units (`viewWidth`, `viewHeight` of `SceneConfig.xml`). The origin is its top left corner, x right, y down. The whole view always fits the window: one scale, centred, bars on the free sides. A scene with no view has a unit per output pixel.

`Camera2DComponent` on a node shows the point at that node in the middle of the view, magnified by `zoom`. A canvas in `Screen` or `SceneView` space stays put under it, so a HUD goes there: `Screen` reaches the window's edges, `SceneView` stays in the view.

