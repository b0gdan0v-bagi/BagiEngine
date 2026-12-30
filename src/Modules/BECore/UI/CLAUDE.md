# UI Module Guidelines

In-app UI drawn through `IRenderer`, in both backends and run modes. ImGui is not involved (it is the tool UI: `.claude/rules/widgets-module.md`). Authoring decision: `AuthoringDecision.md`.

**Adaptivity is the foundation.** Window size, aspect, orientation, safe area, pixel density and user scale are inputs of every layout; **every screen must pass `ValidateOnMatrix` before it is done**.

A screen is a `UIElement` tree owned by a `UICanvasComponent`, which feeds the pure `UICanvasLayout` with the frame's `UILayoutContext` (everything layout depends on besides the tree): `UICanvasScaler` gives scale and bounds, `UIVariants` the `active` style from the authored `style`, `UITreeLayout` each `rect`; hit test and `UILayoutValidator` read the result. `.ui.xml` and `.ui.html` (compiled to the same XML) load as a `UIDocument`, instantiated per canvas.

## Where to read

Each file below loads by itself when a file of its area is read; read it by path when you write a screen from an app.

| Task | Read |
|------|------|
| Layout rules, variants, the validator, the size matrix, a screen test | `.claude/rules/ui-layout.md` |
| A screen in XML, the controls and their fields, a new control, themes, `UIVars` and `UIStrings` | `.claude/rules/ui-controls.md` |
| `ui_tree` / `ui_click` / `ui_type` of the control API | `.claude/rules/ui-control-api.md` |
| A screen in HTML + CSS | `.claude/rules/ui-web.md` |
| Opacity, show / hide transitions, the smooth hover and press | `.claude/rules/ui-transitions.md` |
| Named states of an element (`state:hinted`) | `.claude/rules/ui-states.md` |
| Rounded boxes, borders, gradients, shadows | `.claude/rules/ui-shapes.md` |
| A text field | `.claude/rules/ui-text-field.md` |
| A scroll view (`UIScrollView`) | `.claude/rules/ui-scroll.md` |
| A list or a grid of many items (`UIListView`) | `.claude/rules/ui-virtual-list.md` |
| A table with columns and virtual rows (`UITable`) | `.claude/rules/ui-table.md` |
| A tree of expandable rows (`UITreeView`) | `.claude/rules/ui-tree-view.md` |
| Tabs with pages (`UIPages`), badges, counters | `.claude/rules/ui-tabs-badges.md` |
| Windows over windows and pop-ups (`UIWindows`, `UIWindowLayer`) | `.claude/rules/ui-windows.md` |
| A chart (`UIChartData`, `UIChartComponent`) | `.claude/rules/ui-charts.md` |

## Rules

- **UI code reads the context, never the window.** `UICanvasLayout`, `UILayout`, `UICanvasScaler`, `UIVariants` and the validator stay pure (no scene, window or renderer).
- **A behaviour or a picture is a `UIComponent`, not a class** (`ui-controls.md`, "Components"); a class stays only for what no component can hold. A component holds no pointer to its element: every virtual takes the owner.
- **Edit the tree or an element's `components`, then `Invalidate()`** (`_elements` itself: `OnPropertyWritten("elements")`). The cache notices context and canvas-setting changes itself, not element edits. Until the call a stale draw list still draws a removed element (it holds it alive) and ignores a new clicker or transition. A reflected field changed in the inspector, `opacity` and a theme change are noticed on the next draw.
- **The draw list** (`UIDrawList`, the visible elements flat) is made again only when the layout ran (`GetLayoutRuns()`) or a list changed what is visible or turned its pool (`GetListRevision()`); what is read at draw time (opacity, transition progress, state, theme stamp) is no key of it.
- **Elements and `UITextComponent` are made and freed on the main thread only** (single-thread pools, `Memory/CLAUDE.md`, "Pools").
- **Opacity is paint only.** `UIElement::opacity` and `UICanvasComponent::_opacity` fade a subtree (the tooltip plate is outside the canvas's); an element at 0 is still laid out, hit and in `ui_tree`. The children of an open popup get the canvas opacity, not their ancestors'.
- **Draw only in `OnDraw()`**, input only through `UIInput`; `OnDraw()` adds or removes no nodes or components.
- `CoreManager` declares `_uiInput` and `_uiEnvironment` before `_sceneManager`: a canvas unregisters from `UIInput` in its destructor.
- **Widgets own no app state** (the text field alone writes its bound variable). A choice group, a dropdown, a toggle and a slider only emit `ActionEvent(action, value)`; the app applies it and sets the bound `UIVars` variable (app → `UIVars` → widget), so the screen cannot disagree with the app; a widget keeps UI state only (hover, press, an open list), never the choice. Publish **ids** in variables, **words** in the string table.
- `UIVars` and `UIStrings` are global: a test clears them in `TearDown`.
- **Numbers from a file are hostile.** What reaches the pure geometry (layout, nine-slice, scaler, box mesh) is bounded by `UIGeometryBounds.h`, so no rect, bound or vertex is NaN or infinite; `UIBoxMesh` draws nothing past the bounds and caps what one call appends. Fuzzed by `UiGeometry` (`tests/Fuzz/CLAUDE.md`). The limits of the HTML + CSS parsers and compiler: `ui-web.md`, "Limits".

## Canvases

| `space` | Fills | Unit | Scale |
|---------|-------|------|-------|
| `Screen` | the render output | by `scaleMode` | mode x user scale, within `minScale` / `maxScale` |
| `SceneView` | the scene's **active** view, fitted (`extendToOutput`: the whole output) | a scene unit | the scene's fit |
| `World` | the node's upright rect (`Scene/NodeBox.h`) | a scene unit | the scene's fit and 2D camera; follows the node |

`scaleMode` is Screen only (`ScaleWithScreen`: `match` 0 width, 1 height, between them Unity's geometric blend). `useSafeArea`: `contentBounds` is the safe area, `bounds` stays the canvas (a root child with `ignoreSafeArea` is laid out in `bounds`, and the validator checks it and its descendants against `bounds` only).

- **A scene with view variants** (`Scene/CLAUDE.md`, "View size") picks its view before any canvas lays out, so after a switch `bounds` are the new view and the canvas `variants` choose again.
- **`extendToOutput`** (`SceneView` only; ignored with a warning on the others): `bounds` are the whole output in scene units, with a negative origin where the fitted view leaves bars; `viewBounds` is the view inside them; `transform` stays the scene's fit, so scene points do not move. Everything that lays out (anchors, `x` / `y`, `contentBounds`, `OutsideCanvas`, the variants) uses `bounds`.
- **`showOn="Touch"`** (default `Always`): the canvas shows only on a touch device (`UIEnvironment::IsTouchDevice`: a phone or a tablet, a browser whose primary pointer is coarse, any machine a finger has touched, a touch device of the viewport's size picker) and while the scenes are edited; elsewhere it is as one with `visible="false"` (`IsShown()`). Each draw decides and the events keep the answer, since the viewport's override lasts for its scene pass only.
- **Regions** are named rects the app publishes with `SetRegion` (`ui-layout.md`, "Named regions"); not saved, no `Invalidate()`.
- **Draw order** is the scene's (layer, then scene order); **input order** is the same, topmost asked first, so a canvas interleaves with the scene's pointer targets by what is drawn on top (`Input/CLAUDE.md`). `OnPointerLeave` clears the hover, tooltip and pointer-over that follow that pointer; a mouse keeps its held press, a finger does not.
- **Input:** a canvas consumes a mouse event on a hit-testable element (`blocksInput`, `IsInteractive()`: the `interactive` field or a `UIInputClicker`, or a component that `TakesPointer()`) by the last draw's layout; hover over one is consumed except a drag that began elsewhere; a press it took is followed to its release (taken buttons are per pointer, so another finger's drag of the game stays the game's, and `TakeButton` / `ReleaseButton` name the pointer); a `modal` canvas consumes everything while shown; hidden, `inputEnabled` off and inactive-scene canvases consume nothing, nor does a disabled one, which also forgets its pointer state and popups and is off screen to `ui_tree` and the editor (pick, outline, drag, overlays). Hit testing: child before parent, later sibling first; only a scroll view clips its children (draw and hit). The editor's `UICanvasLayout::PickElement` walks the same way but also finds an element that only draws, never the root.
- **One press, one pointer:** the pressed element is one pointer's, and only that one drives it (`OnDrag`, the text selection) and ends it (the click). Meanwhile another pointer's events that hit an element (or any, on a `modal` canvas) are consumed and do nothing, and the rest are the game's; held controls stay apart from this. A press whose release was lost must not block the others, so it goes with no click when its finger leaves, when its pointer moves with no left button, and when `InputMap` releases every pointer. The first two also free the taken left button, so the pointer's motions are the app's again. A new source of motions sets the held buttons in `state`, the motion just before an up included.
- **Held controls:** an element with a component that `HoldsPointer()` takes each pointer that goes down on it apart from the canvas's one press, hover, tooltip, scroll and click (`UICanvasHolds`), so fingers hold several controls while another clicks a button or drags the game. `OnHold` comes at the press and at each motion, `OnHoldEnd` once: at the release, or when the canvas or the element can no longer follow it (hidden, disabled, covered by a window, gone from the draw, the pointer left, the active scene changed, the canvas destroyed). The pointer stays the control's until it is up. A second pointer on a held element, and any on a locked or disabled one, is consumed and holds nothing.
- **Popups** (a dropdown's list): out of the flow, with no rect while closed; open, drawn after the whole tree and hit-tested before it. A left press anywhere else closes the popup and is **consumed** with its release. One popup per canvas (the newest wins).
- **Tooltips:** a hover shows it after a delay; a touch has no hover, so a long press shows it, and that press is **no click**. The plate is drawn last, over the popups, by a text element the canvas owns: it is no child, so hit testing, `ui_tree` and the validator never see it and it takes no input.
- **Pointer hooks:** `OnClick` on release over the same element; `OnPress` / `OnDrag` of an `IsInteractive()` element, in canvas units. A drag that a scroll view takes ends the press with no click (`ui-scroll.md`). The components of the hovered element get `OnPointerOver` at every motion, a held button or not, and `OnPointerOut` on every way the hover ends; a finger hovers only while it is down. A wheel turn goes to their `OnWheel` first, and to the scroll views only when none used it.
- **Show / hide:** `SetVisibleByName` for the canvas; `SetElementVisible` / `SetElementVisibleByName` for one element (sets `style.visible`; a variant still wins). Transitions, of the canvas too, and who gets input during one: `ui-transitions.md`, all off by default. The tooltip is hidden while the canvas transitions.
- RmlUi (`RmlUiHost`) is a separate front-end with its own DOM, which the editor, the validator and `ui_tree` do not see into. `UICanvasSeam` is what its component shares with a canvas (scaler params, layout context, `extendToOutput`, input).

## A changed screen file

`UIDocumentHotReload` watches `assets` (only there) in both run modes. A changed `.ui.xml`, `.ui.html` or a style sheet one links, also one that did not exist yet, rebuilds every canvas of the loaded scenes that has the screen as `source`, with no call of the app; a `WatchFile` of the app runs after the rebuild.

- **Stays:** `UIVars`, regions, the inline elements and variants, the root elements code added, a button the canvas holds (its release still does not reach the app).
- **Lost:** whatever code set on elements of the file and the elements it added inside them; popups and pointer state are dropped. A held element pointer is stale: a component watches the file or looks the element up by name.
- A file with an error keeps the old screen with one warning, and a removed file keeps it too. For a `.ui.html` the errors are markup or a style sheet that is not whole (a tag or block never closed or cut off, a comment or `{` of a sheet never closed, a limit that ended the read) and no element at all; what else the compiler reports refuses nothing. A first load shows what can be read. The same content rebuilds nothing.
- When the rebuilt canvas's scene is the one of `SceneEditHistory`, the steps are dropped: they address elements by path. They go also for a changed screen when the history holds element steps of a canvas that is gone, replaced or has its `source` written by a step (`SceneEditHistory::AddressesGoneCanvas`): an undo would bring it back on the new file. A screen that left the resource cache has nothing to compare with and counts as changed. After a change during a Play the steps from before it go at the Stop.
- `Reload(path)` is for a caller that cannot wait for the watch.
- A written `source` (`scene_set`, the inspector, an undo) rebuilds the canvas the same way: what stays and what is lost is as above. An empty or unloadable one leaves no element of a file, as a load of the scene would.

## Editor preview

`ViewportWidget` previews other shapes (presets, devices, a custom size) without resizing the window: a device or custom size renders the target at exactly that size, so canvases lay out for the real size. The viewport's mouse is the app's input, in target pixels (in the input mode `Edit` the app gets no press). In its scene pass it holds `UIEnvironment`'s safe-area and pixel-density overrides, so canvases never see the window's metrics. The target size picks the scene's view variant; a combo forces one through `Scene::SetViewOverride`.

The "Overlays" popup draws safe area, view and canvas bounds, regions, and touch targets (red under `minTouchSize` by the validator's rule); `ViewportUIDebug` adds how the layout came about, the validator's findings in place and in the window "UI Findings". Findings are cached; their key includes `UIStrings`, as a language switch runs no layout. RmlUi documents are in none of the overlays.

**Other shapes** (`ViewportUIShapes`): the selected element's rect is outlined in each checked device; `UIElementShapes` lays the live canvas out for each and gives it back whole. Limits: only a `Screen` canvas; regions are what the app published for the live shape, so an element under one is `approximate` (dashed); a shape does not choose another scene view.

The choice (shape, safe area, overlays; not the forced view) is an editor setting in `preferences.json`, never in `Scene::Serialize`.

## Editor

The "UI elements" section of `SceneEditorWidget` (`UIRectInspector`) edits the authored `style`, never `active`, and invalidates the canvas at every change. On Save the changed rects of a node-file instance that is the scene's only one of its file and inside no other instance go into `config/<ref>.xml` as a text patch of its `<element>` rects (`UINodeFileSave`: path, `type` and `name` must match; an attribute that parses equal stays as written); else the edit stays a patch in the scene file (`Scene/CLAUDE.md`, "Saving"). The Scene Editor writes no `.ui.xml`. The viewport edits the same rect (`widgets-module.md`, "UI elements").

The pure parts of these tools (`UIRectEdit`, `UIAnchorPresets`, `UIPreview*`, `UIElementDrag`, `UIElementShapes`) have no `BE_WITH_EDITOR` gate, so `BagiEngineTests` tests them. `UICanvasLayout::PickElement` and `UIPreviewOverlay::CanvasBounds` also serve `scene_pick` in every build.

## Screen documents

`UIFileDocument` (an `XmlFileDocument`, `BECore/Widgets/`): a `.ui.xml` edited by property path, with no canvas (`control-document-api.md`).

- A save patches what changed: fields, and elements and components added or taken out; a new one is written without its defaults. Comments, attribute order, explicit defaults, unknown attributes and what does not load (`enabled="false"`, a second component of a type) stay, and the layout where `XmlLayoutMerge` can carry it.
- It is never rewritten whole, which would lose those: a patch that does not load as the document is `save_failed`.
- `Put` and the list methods change nothing when the result does not read strictly.
- A file that loads with an error is `not_editable`: no patch of it could be checked.
- A file changed on disk drops the unsaved edits, and the next save notes it (no merge).

## Not done

Fonts and shape values as theme tokens: a numeric token needs a new grammar in every length field. Regions in the HTML + CSS front-end. A round hit test for round buttons, a tooltip style per app (`UITooltip`'s constants), a hover command in the control API. Button sounds, keyboard / gamepad navigation, a vertical or range slider, OS language detection, ordinal and range plurals.
