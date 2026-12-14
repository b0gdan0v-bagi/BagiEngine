# UI Module Guidelines

In-game UI drawn through `IRenderer`, in both backends and run modes. ImGui is not involved (it is the tool UI: `.claude/rules/widgets-module.md`). Authoring decision: `AuthoringDecision.md`.

**Adaptivity is the foundation.** Window size, aspect, orientation, safe area, pixel density and user scale are inputs of every layout; **every screen must pass `ValidateOnMatrix` before it is done**.

```
UICanvasComponent (scene component; reflected fields: space, scaleMode, ...)
  ▼ owns and feeds with the frame's UILayoutContext
UICanvasLayout (pure) ── UICanvasScaler::Resolve → scale, bounds, safeBounds, contentBounds, ViewTransform
                      ── UIVariants::Apply       → `active` style of every element
                      ── UITreeLayout::Run       → `rect` of every element (UILayout: the rules)
                      ── HitTest, Validate (UILayoutValidator)
  ▼
UIElement tree (root = the canvas)
```

## Where to read

Each file below loads by itself when a file of its area is read; read it by path when you write a screen from a game.

| Task | Read |
|------|------|
| Layout rules, variants, the validator, the size matrix, a screen test | `.claude/rules/ui-layout.md` |
| A screen in XML, the controls and their fields, a new control, `UIVars` and `UIStrings` | `.claude/rules/ui-controls.md` |
| `ui_tree` / `ui_click` / `ui_type` of the control API | `.claude/rules/ui-control-api.md` |
| A screen in HTML + CSS | `.claude/rules/ui-web.md` |
| Opacity, show / hide transitions, the smooth hover and press | `.claude/rules/ui-transitions.md` |
| Rounded boxes, borders, gradients, shadows | `.claude/rules/ui-shapes.md` |
| A text field | `.claude/rules/ui-text-field.md` |

| Class | Role |
|-------|------|
| `UILayoutContext` | everything layout depends on besides the tree (output size, density, display scale, safe area, user scale, view size, World node box); `operator==` |
| `UIEnvironment` (`CoreManager::GetUIEnvironment()`) | `UISettings` from `config/UIConfig.xml`, `MakeContext`; `SetSafeAreaOverride` / `SetPixelDensityOverride` for the editor viewport |
| `UIElement` | `FACTORY_BASE` node: `name`, `layout`, `style` (authored) / `active` (after variants), `rect`, `children`, `blocksInput`, `interactive`, `ignoreSafeArea`, `color`, virtual `CheckContent()`; the list `components`, the runtime state flags (`selected`, `groupDisabled`) and the state fills; `GetTooltipText()` |
| `UIComponent` (`UIImageComponent`, `UITextComponent`, `UIInputClicker`, `UITooltipComponent`, `UIToggleComponent` + `UISwitchComponent`, `UISliderComponent`, `UITextFieldComponent`) | a behaviour or a picture of an element: a text, a picture, a button, a toggle and a slider are `UIElement` + components, not classes (`UIPanel`, `UIStack`, `UISegmented`, `UIDropdown`, `UIProgressBar` stay classes: no component holds a nine-sliced panel, a container, a group or popup behaviour, or a read-only bar). `UIDropdown`'s header is a `UITextComponent` on the dropdown: `UIElement::GetComponentArea()` and `GetTextOverride()` are the two hooks it answers) (`.claude/rules/ui-controls.md`, "Components"). A component holds no pointer to its element: every virtual takes the owner |
| `UIStateLook`, `UITextPainter` | pure: the hover / pressed / selected / disabled look of a box and of a tint (the clicker element, `UIDropdown` and the components share it; `checked`, a toggle that is on, is for the switch only and is handed down to the children of a state owner like `hovered`; a clicker with `stateLook="false"` leaves its box still), the text machinery of `UITextComponent` (layout cache, font, draw, measure, fit check) |
| `UICanvasLayout` | the pure pipeline with a cache, `HitTest`, `Validate` |
| `UIDrawList` | what a canvas draws: the flat pre-order list of its visible elements (scope ends, owner-state slots, popup sections), made again when `GetLayoutRuns()` moved (`GetDrawListBuilds()` counts); opacity, transition progress, state and theme stamp are read at draw time, so they are no key |
| `UIThemes` (`CoreManager::GetUIThemes()`) | the colour themes: tokens per theme from `config/UIThemes.xml`, a current theme switched at run time with a version, fallback to the default theme (the model is `UIStrings`); declared `<contrast>` pairs (`GetContrastPairs()`, no input of drawing), `Remove` and `RemoveTheme` undo a colour or a theme; `LoadFromXml` problems are one short line each |
| `UIContrast` | pure WCAG 2.x `WcagContrastRatio` (1..21; a translucent plate is composited on black) |
| `UIColor`, `UIText` / `UIAttr` | colors (a literal or a theme token `@name`: `token` is the reference, the channels the resolved value) and the state shifts; text forms of lengths, edges, colors, numbers |
| `UIDocument`, `UIDocumentLoader` | a `.ui.xml` file, `Instantiate` per canvas |
| `UIFileDocument` | a `.ui.xml` edited as data and saved back ("Screen documents") |
| `UIWebCompiler`, `UIWebDocumentLoader` | `.ui.html` + CSS to the XML above (`ui-web.md`); a `<button>` is the composed form (`UIElement` with a clicker, text, tooltip; the icon in children); a segment of a `data-widget="segmented"` too; a text is `UIElement` + `UITextComponent`, an `img` `UIElement` + `UIImageComponent`. **Limits** (constants of the parsers and the compiler; far above any screen): over one, the report gets one entry and the rest of the document or sheet is left out (an element's extra attributes, a block or selector over its limit are left out alone); matching work (a selector tried, a compound checked, a `class` scan) has a total (`kMaxCascadeWork`) that also stops the matcher; a report's messages and sources are cut and free of control characters |
| `UIGeometryBounds.h` (`UIBounds`) | the numbers of a content file that reach the pure geometry (`UILayout`, `UINineSlice`, `UICanvasScaler`, `UIBoxMesh`) are bounded: `Bound` takes NaN to 0 and cuts to ±`kMaxExtent`, a canvas scale stays in [`kMinScale`, `kMaxScale`], so no rect, bound or vertex is NaN or infinite, whatever a file writes. `UIBoxMesh` draws nothing for a number past the bound or a scale outside the range, and a call appends at most `kMaxVerticesPerCall` / `kMaxIndicesPerCall`. Fuzzed by `UiGeometry` (`tests/Fuzz/CLAUDE.md`) |
| `UIChoice` | what a child of a `UISegmented` / `UIDropdown` is (an element with a clicker): `IsOption`, `GetValue`, `GetText`, `SyncOptions` (`ui-controls.md`, "Components") |
| `UIRegionSet` | the named rects (canvas units) a game publishes for a canvas; an element with `region` lays out inside one (`ui-layout.md`, "Named regions") |
| `UIRectEdit` | the inverse of `UILayout::ResolveRect` (`SpecForRect`: a wanted rect to a spec, only numbers change; `exact` false when limits or aspect forbid it), the px / % switch that keeps the layout, the region names of a picker |
| `UIRectFilePatch`, `UINodeFileSave` | an element of the scene to its `<element>` in a node file (path, `type` and `name` must match) and the rect attribute edits that make the file read as live; the edits of a scene into the text of its node files through `XmlTextPatch` (`Config/CLAUDE.md`), only `style.rect`, an attribute that parses equal stays as written |
| `UIAnchorPresets` | the Unity grid of sixteen anchors, `Match` of a spec, `Apply` that changes the anchors and keeps the rect on screen, `SetAnchors` the same for custom anchors |
| `UIElementDrag`, `UIElementShapes` | the pure part of dragging an element in the viewport, and of laying the live canvas out for other devices and giving it back |
| `UIPreview`, `UIPreviewOverlay` | the viewport's shapes, devices, zoom and safe areas; the rects of its overlays |

## Rules

- **UI code reads the context, never the window.** `UICanvasLayout`, `UILayout`, `UICanvasScaler`, `UIVariants` and the validator stay pure (no scene, window or renderer).
- **Edit the tree or an element's `components`, then `Invalidate()`** (`_elements` itself: `OnPropertyWritten("elements")`). The cache notices context and canvas-setting changes itself, not element edits. Until the call a stale draw list still draws a removed element (it holds it alive) and ignores a new clicker or transition. A reflected field changed in the inspector, `opacity` and a theme change are noticed on the next draw.
- **Opacity is paint only.** `UIElement::opacity` and `UICanvasComponent::_opacity` multiply into the alpha of every draw of a subtree (`ScopedOpacity`; the tooltip plate is outside the canvas's); an element at 0 is still laid out, hit and in `ui_tree`. The children of an open popup get the canvas opacity, not their ancestors'.
- **Draw only in `OnDraw()`**, input only through `UIInput`; `OnDraw()` adds or removes no nodes or components.
- **A picture takes a sprite material** (`UIImageComponent::material`, `Renderer/Material/CLAUDE.md`): taken at the draw, so a write needs no call.
- `CoreManager` declares `_uiInput` and `_uiEnvironment` before `_sceneManager`: a canvas unregisters from `UIInput` in its destructor.
- **Widgets own no game state** (the text field alone writes its bound variable). A choice group, a dropdown, a toggle and a slider only emit `ActionEvent(action, value)`; the game applies it and sets the bound `UIVars` variable (game → `UIVars` → widget), so the screen cannot disagree with the game; a widget keeps UI state only (hover, press, an open list), never the choice. Publish **ids** in variables, **words** in the string table.
- `UIVars` and `UIStrings` are global: a test clears them in `TearDown`.

## Canvases

| `space` | Fills | Unit | Scale |
|---------|-------|------|-------|
| `Screen` | the render output | by `scaleMode` | mode x user scale, within `minScale` / `maxScale` |
| `SceneView` | the scene's **active** view, fitted (`extendToOutput`: the whole output) | a scene unit | the scene's fit |
| `World` | the node's upright rect (`Scene/NodeBox.h`) | a scene unit | the scene's fit; follows the node |

`scaleMode` (Screen only): `ConstantPixelSize`, `ConstantPhysicalSize`, `ScaleWithScreen` (against `referenceWidth` x `referenceHeight`; `match` 0 width, 1 height, between them Unity's geometric blend). `useSafeArea`: `contentBounds` is the safe area, `bounds` stays the canvas (a root child with `ignoreSafeArea` is laid out in `bounds`, and the validator checks it and its descendants against `bounds` only).

- **A scene with view variants** (`Scene/CLAUDE.md`, "View size") picks its view in `Scene::Draw` before any canvas lays out; `MakeCanvasContext` reads the active size, so after a switch `bounds` are the new view and the canvas `variants` choose again.
- **`extendToOutput`** (`SceneView` only; ignored with a warning on the others): `bounds` are the whole output in scene units, with a negative origin where the fitted view leaves bars; `viewBounds` is the view inside them; `transform` stays the scene's fit, so scene points do not move. Everything that lays out (anchors, `x` / `y`, `contentBounds`, `OutsideCanvas`, the variants) uses `bounds`.
- **Regions** are published by the game through `UICanvasComponent::SetRegion` at every change of its layout; they are not saved and need no `Invalidate()`.
- **Draw order** is the scene's (layer, then scene order); **input order** is the same order, `Scene::GetInputOrder(*this)`, topmost asked first (refreshed every draw, also while hidden): a canvas interleaves with the scene's targets (`PointerTargetComponent`, `ClickableComponent`) by what is drawn on top, `Input/CLAUDE.md`. `OnPointerLeave` clears hover, tooltip and pointer-over, not a held press.
- **Input:** a canvas consumes a mouse event on a hit-testable element (`blocksInput`, or `IsInteractive()`: the `interactive` field or a `UIInputClicker`) by the last draw's layout; hover over one is consumed except a drag that began elsewhere; a press it took is followed to its release; a `modal` canvas consumes everything while shown; hidden, `inputEnabled` off and inactive-scene canvases consume nothing, nor does a disabled one, which also forgets its pointer state and popups and is off screen to `ui_tree` and the editor (pick, outline, drag, overlays). Hit testing: child before parent, later sibling first; children are not clipped. The editor's `UICanvasLayout::PickElement` walks the same way but also finds an element that only draws (a `color` or components), never the root.
- **Popups** (`UIElement::HasPopupChildren`, a dropdown's list): out of the flow, with no rect while closed; open, drawn after the whole tree (found through the draw list's popup owners, so a canvas with none walks nothing) and hit-tested before it. A left press anywhere else closes the popup and is **consumed** with its release. One popup per canvas (the newest wins).
- **Tooltips:** a hovered element with a tooltip (`UIElement::GetTooltipText`: the `UITooltipComponent` text) shows it after `UITooltip::kHoverDelay`; a touch (`IsTouchPointer(which)`) has no hover, it shows it when the press has lasted `kLongPress`, and that press is **no click** (the release is swallowed); it lingers `kTouchLinger`. A press, a hidden or input-less canvas and leaving the element hide it. The canvas holds `UITooltip::Tracker` (the pure rule) and draws the plate last, over the popups, with a text element of its own (an element with a `UITextComponent`, made at the first tooltip): it is no child, so hit testing, `ui_tree` and the validator never see it and it takes no input.
- **Pointer hooks:** `OnClick` on release over the same element; `OnPress(x, y)` / `OnDrag(x, y)` of an `IsInteractive()` element, in canvas units; they run last.
- **Show / hide:** `UICanvasComponent::SetVisibleByName`; one element: `SetElementVisible` / `SetElementVisibleByName` (sets `style.visible`; a variant still wins).
- **Transitions** (one page, `.claude/rules/ui-transitions.md`): a show / hide keeps the authored `visible` as the target, the state look eases by `stateDuration`; all off by default.
- **Canvas show / hide transition:** the `_transition*` fields (duration 0 = none: the change shows in the same frame; a `UITransitionSpec`) animate a change of `_visible`: the canvas is drawn while it leaves (opacity, scale about the centre of its bounds, slide, composed with its view transform). Input: a hidden canvas takes none **at once**, unless `_transitionInput`; a canvas that is showing without `_transitionInput` consumes events and delivers none. The tooltip is hidden while it transitions.
- RmlUi (`RmlUiHost`) is a separate front-end with its own DOM, which the editor, the validator and `ui_tree` do not see into. `UICanvasSeam` is what its component shares with a canvas: scaler params, layout context, the `extendToOutput` warning and `UICanvasInput` (input order, taken buttons).

## Editor preview

`ViewportWidget` previews other shapes without resizing the window. Its size picker offers Free (the panel), presets, devices and a custom size. A device or custom size renders the target at exactly that size, so canvases lay out for the real size, shown at a zoom of at most 100%; the mouse and the overlays are mapped through it. The viewport's mouse is the game's input (`UIInput::Dispatch*` in target pixels, the `which` of a touch or a pen kept); in the input mode `Edit` (or Alt held in `Play`) the game gets no press, motion or wheel and the click is `ViewportEditClickEvent`. In its scene pass the viewport holds `SetSafeAreaOverride` and `SetPixelDensityOverride(1)`, so canvases never see the window's metrics. The target size picks the scene's view variant; a combo forces one through `Scene::SetViewOverride` (`Scene/CLAUDE.md`).

The "Overlays" popup toggles the safe area, the view bounds (the fitted view, bars tinted), the canvas bounds, the touch targets and the regions, all from `UIPreviewOverlay` in output pixels. A touch target is a visible interactive element of a laid-out canvas, red under `minTouchSize` by the rule of `UILayoutValidator`. RmlUi documents are not in the overlays.

Four more overlays show how the layout came about (`ViewportUIDebug`, off by default, stored): the rect of every visible element tinted by depth, the anchors (`AnchorsOf`; none for a child of a stack or a popup element), the design rectangle (`DesignRect`, a `ScaleWithScreen` Screen canvas) and the findings of `UILayoutValidator` drawn in place, a colour per kind. Each canvas has a runtime switch (not stored). Marks and findings (`UIFindingsCache`) are made again only when their key moved (findings: a change of `UIStrings` too, as a language switch runs no layout). The String Table's highlight (`ViewportTextFitHighlightEvent`) draws `TextDoesNotFit` alone, cut texts too (`reportCutText`). With "Findings" on, the window "UI Findings" lists the cached issues per canvas; a click emits `SelectUIElementRequestEvent{scene, node, source}`, which `SceneEditorWidget` answers by selecting the node and, when `ScenePick::FindElement` still finds the pointer, the element.

**Other shapes** (`ViewportUIShapes`, the popup; session state): the selected element's rect is outlined, with the device name, in each checked device as the same fractions of the image. `UIElementShapes::Collect` lays the live canvas out for each shape and gives it back whole (cached: `UIElementShapesCache`). Limits: only a `Screen` canvas; regions are what the game published for the live shape, so an element under one is `approximate` (dashed); a shape does not choose another scene view.

The choice (shape, safe area, overlays; not the forced view) is an editor setting: `EditorSettings` stores it in `preferences.json` (`viewportPreview`, the device by name), never in `Scene::Serialize`.

## Editor

The "UI elements" section of `SceneEditorWidget` (`UIRectInspector`, only with the editor) shows a node canvas's element tree and the selected element's rect inspector. It edits the authored `style`, never `active`, and invalidates the canvas at every change. On Save the changed rects of a node-file instance that is the scene's only one of its file and inside no other instance go into `config/<ref>.xml` as a text patch of its `<element>` rects (`UINodeFileSave`); else the edit stays a patch in the scene file (`Scene/CLAUDE.md`, "Saving"). The Scene Editor writes no `.ui.xml`.

`UIRectEdit`, `UIAnchorPresets`, `UIPreview*`, `UIElementDrag` and `UIElementShapes` are editor-only (`src/Widgets`); `UICanvasLayout::PickElement` and `UIPreviewOverlay::CanvasBounds` also serve `ScenePick` (`scene_pick`, every build). No `BE_WITH_EDITOR` gate: they are pure and tested from `BagiEngineTests`.

The viewport edits the same rect (`ViewportUIGizmos`, `widgets-module.md`, "UI elements"). The pure part is `UIElementDrag`: `BoxOf`, `CanDrag`, the handles, `Resize`, `Snap`, the anchor petals. The wanted rect becomes a spec with `UIRectEdit::SpecForRect`; a petal drag goes through `UIAnchorPresets::SetAnchors`.

## Screen documents

`UIFileDocument` (an `XmlFileDocument`, `BECore/Widgets/`): a `.ui.xml` edited by property path, with no canvas (`control-document-api.md`).

- A save patches only the changed fields of the file's elements: comments, attribute order, explicit defaults, unknown attributes and what does not load (`enabled="false"`, a second component of a type) stay, and the layout where `XmlLayoutMerge` can carry it.
- It is never rewritten whole, which would lose those: a patch that does not load as the document is `save_failed`.
- A file that loads with an error is `not_editable`: no patch of it could be checked.
- A file changed on disk drops the unsaved edits, and the next save notes it: no merge, because elements are paired by place.

## Not done

Fonts and shape values as theme tokens: a numeric token needs a new grammar in every length field. Regions in the HTML + CSS front-end. A round hit test for round buttons, a tooltip style per game (`UITooltip`'s constants), a hover command in the control API. Button sounds, keyboard / gamepad navigation, scrolling, clipping, a vertical or range slider, a drag over the control API, OS language detection, plural forms, hot reload.
