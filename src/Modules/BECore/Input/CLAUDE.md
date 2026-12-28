# Input

`UIInput` (`CoreManager::GetUIInput()`) is the one door for mouse input. `SDLEventsProvider` (`SDL/CLAUDE.md`), `ViewportWidget` (the editor viewport, through `ViewportPointer::Forward`) and the control API's `ui_click`, `click_at`, `drag_at`, `wheel_at` and `scene_click` call `DispatchMouseButtonDown/Up`, `DispatchMouseMotion`, `DispatchMouseWheel`; none of them emits the `SDLEvents` mouse events itself. Positions are render output pixels.

## The walk

- Registered `IUIInputHandler`s are asked topmost first: the higher `order`, among equals the later registered. A handler is asked only when its `ContainsPoint(x, y)` holds (default `true`: a canvas decides for itself); the first `true` answer consumes the event. Only an event nobody consumed is emitted raw for app code, so a click on a button does not also hit the board under it. A press nobody consumed starts no capture.
- **The order key is the draw position of the handler's place:** `Scene::GetInputOrder(component)` = node draw rank times `Scene::kMaxComponentsPerNode` plus the component's index on the node. Canvases, RmlUi documents and scene targets all register with it and refresh it in `OnDraw()` (also while hidden) by `Unregister` + `Register` only when it changed, so they cover each other as they are drawn. An app component that listens to raw mouse events is the bottom of the order.
- **A scene target** is a `PointerTargetComponent` (`Scene/Components/`; `ClickableComponent` is its smallest subclass), a handler that registers in `OnAttached`, unregisters in its destructor, stamps `Scene::GetDrawPass()` in `OnDraw()` and keeps `HitClip::FromRenderer()` there. `ContainsPoint` is false unless it is enabled, its scene is active, it drew in the current pass (a hidden node or an inactive scene draws nothing, so takes nothing; a pass counter of 0, a test that never draws, counts as drawn) and the point is inside its clip and its shape. An app derives from it, never from `IUIInputHandler` directly, so the draw-order work cannot be forgotten: `OnAttached`, `OnDraw` and `OnEnabledChanged` are `final`, the derived class overrides `OnTargetAttached` / `OnTargetDraw` / `OnTargetEnabledChanged`. A disabled target gets no callback and forgets the pointers over it, with no exit; `UIInput` keeps a press it held, so that release is not the app's. The base is concrete (the reflection generator needs it for the factory): a bare one in a scene file takes the motion over its shape and no press or wheel.
  - **Shape** (`PointerShape`, scene units): the node's box (default), an explicit rect, a circle or an ellipse inscribed in the explicit rect (in the node's box when none is given), or `ContainsScenePoint` overridden. A shape taken from the node's box is tested in box space (`NodeBox`), so it turns, scales and shears with the node; an explicit rect is in scene space and never turns (the code that sets it names scene coordinates). An override tests another shape the same way with `ShapeContains`. Edges are inside; a zero size, a box that cannot be inverted or a NaN point is outside.
  - **Callbacks** carry a `PointerEvent` (scene and output position, `which`, `button`, `clicks`, `touch`): `OnPointerPress` returns `true` to take the press (it is then held and the target gets `OnPointerDrag` for every motion of that pointer and `OnPointerRelease` for its up, wherever the pointer is); `OnPointerMove` returns `true` (the default) to take a motion over the shape, so what is drawn below gets no hover; `OnPointerWheel` returns `true` to take the wheel (default no). `OnPointerEnter` comes with the first motion of a pointer on the shape, before `OnPointerMove`; a declined `OnPointerMove` (`false`) sends `OnPointerExit` at once, and what is below gets the motion; a taken one ends in `OnPointerExit` when the pointer goes to another handler or off the shape. A target that wants no hover at all answers `false` from `ContainsScenePoint`.
  - **The press list is `UIInput`'s:** a target cannot ask in `OnMouseButtonUp` whether a release is its own, because the dispatcher ended the capture before calling it, so `UIInput::HoldsPress(handler, which)` (a motion of its drag, not of a pointer that passes) and `IsDeliveringCapture(handler)` (true only inside the up of the held press) answer it. The release of another button or pointer, and a motion while a button of the app is held, are therefore the app's: **app code gets no raw down over a target's shape, and raw motion and up only of a press the app holds.**
  - **A callback may destroy the component** (a scene switch): the base touches no member after a callback that can be followed by another call, and a derived class copies what it needs before the call that may destroy it.
  - `ClickableComponent` (`_actionName`, `_shape` Rect or Ellipse, `_blocksInput`) emits the action on a press; `_blocksInput` takes the press and the motion over the shape even with no action, a shield for what is drawn below. Both fields are optional with the old behaviour as default, so an old file means the same and there is no migration step.
  - **`ClipRectComponent`** (no fields): the node's upright rect (scaled, not turned; `Scene/NodeBox.h`) clips the node, its subtree, what it draws and what it hits: the targets read the renderer's clip as they draw, so a point outside the clip reaches the handler below. `SceneDrawSystem` applies it (each entry of the draw list names its clip owner in the list's clip table), because the draw order is by layer and not by subtree; nested clips intersect up to `SceneDrawSystem::kMaxClipDepth`.
- **A 3D target** (`PointerTarget3DComponent`, `Scene/Spatial/CLAUDE.md`, "Pointer targets") is the exception to the order key: it registers at `Scene::kSpatialInputOrder`, under every 2D handler, and asks the camera's pick instead of its clip and shape. `GetDispatchSerial()` numbers the dispatch in progress, so that pick is made once per event and not once per target.
- A handler answers `true` only for what it used. `OnPointerLeave(which)` is called once when the pointer it was over (the last motion it consumed) goes to another handler or to nothing.

## Back

`DispatchBack()` has no position: it asks every handler's `OnBack()`, topmost first, until one answers `true` (default `false`) or `BlocksBack()` (a modal canvas). A canvas answers for the windows it shows (`.claude/rules/ui-windows.md`, "Back"). Its callers are `AppLifecycle::OfferBack()` and, for Escape, `InputMap::DispatchKeyDown`; nothing raw is emitted when nobody takes it.

## Capture and hover

`PointerTracker` keeps, per pointer (`which` of the event) and button, the handler that consumed a press, and per pointer the hover. The up of a held press goes to its holder first, wherever the pointer is and whatever `ContainsPoint` says, and is consumed whatever the holder answers (a release never leaks to the app or to a handler that did not see the press); the motion of a pointer that holds a press goes to the holder first, and the walk goes on without it when it answers `false`. A handler therefore needs no pressed state of its own for the release (a canvas keeps its own for its elements; the capture is the second line). `Unregister` forgets the handler's captures and hover at once, so a handler that re-registers to change its order loses a held press: do it only when the order moved.

## Pointers and touch

`which` is the pointer id (`PointerId.h`): a mouse instance id, `SDL_TOUCH_MOUSEID` and `SDL_PEN_MOUSEID` as SDL gives them, and a finger as `kFingerPointerBase` plus a place of `FingerPointers` (8 at once, the ninth gets no events; a place is reused once its finger is up). Capture and hover are per `which`, so two fingers hold two presses on two targets. The provider turns SDL finger events into the same motion, down and up as the mouse takes, under the same gates (pause, ImGui capture), a cancelled finger releases its press, and a lifted one ends its hover (`UIInput::EndHover`: SDL sends no leave). The mouse events SDL synthesizes from touch (`SDL_TOUCH_MOUSEID`) are dropped while SDL finger events are enabled, since they are the same touch again; a platform that only sends those keeps them as its single pointer. A trackpad, a pen's touch and a finger with no window are not fingers. The editor viewport has one pointer (ImGui has one) and passes the `which` of touch and pen. `PointerEvent::touch` is `IsTouchPointer(which)`.

## Text focus

`UITextInput` (`GetUIInput().GetTextInput()`) holds the one text focus of the program; an `IUITextHandler` (a text field) takes it with `Focus`. While one holds it the main window has text input on (`IMainWindow::StartTextInput`), and typed text, the composition of an input method, key downs and pastes are the holder's: `SDLEventsProvider` hands them to the `Dispatch*` first (key downs through `InputMap::DispatchKeyDown`) and keeps a consumed one from app code, under the same gates as keys (pause, ImGui capture). Key ups always pass, so a key held since before the focus is released. Android Back blurs and goes no further. Without a holder nothing changes.

- The focus ends by `Blur` or another `Focus` (the old holder gets `OnTextFocusLost`), by `Release` (no callback: a destructor), by a left press through `UIInput` that neither the holder claims (`Claim`) nor anything focuses during its walk ("a click outside", whoever takes it, also nobody) and by `Update` (once a frame) when `KeepsTextFocus()` is false.
- `Update` gives the window the holder's area (output pixels there, window units to the window; whoever shows the output inside the window, as the editor's viewport does, says where with `SetOutputPlacement`) when it moved. A text input that ended by itself is started again under ImGui (its SDL backend stops the window's text input with its own text boxes); without ImGui the person closed the keyboard, so it blurs. A window that never said text input was on is not read that way. A blur leaves it on while an ImGui text box types.
- A callback may destroy the holder or move the focus: `UITextInput` reads nothing of a handler after an `On*` call. A steady `Update` allocates nothing.

## Input actions

`InputMap` (`CoreManager::GetInputMap()`, `InputMap.h`) turns keys, mouse buttons and gamepads into named **actions** (down or up) and **axes** (-1 to 1; a mouse axis apart). An action is the one currency: whatever pressed it, the map emits the `InputEvents::ActionEvent` a button sends, with an empty `value`.

`config/InputActions.xml` (`InputActions.h`) holds one source per row; an app's file replaces the engine's whole. `<actions>`: `action` plus one of `key` (SDL scancode name, so a place on the keyboard whatever its layout), `mouse` (`left`, `right`, `middle`), `button` (SDL gamepad button name) or `gamepadAxis` with `threshold`, whose sign is the direction. `<axes>`: `axis` plus `negativeKey` / `positiveKey`, `negativeButton` / `positiveButton`, `gamepadAxis` with `deadzone`, the rest of the travel rescaled to the full range, or `mouse` (`x`, `y`; +y down) with `sensitivity`. Of the rows of one axis the largest magnitude wins. A bad row is one `LOG_ERROR` and is skipped. The map is rebuilt on `ConfigChangedEvent` of the config, releasing all, and its action names go into `ActionsLibrary`.

- **A mouse axis** (mouse rows only: a movement and a deflection do not compare) reads how far the mouse moved for the last game frame, in SDL's window units (never times the pixel density or a zoom) times `sensitivity`: not clamped and never times `dt`, so it is read in `update` (each fixed step of a frame would see all of it). Feeders call `AddMouseMovement`, which only sums; `LatchMouseMovement` in `CoreManager::UpdateGame` hands the sum to one game frame, so what is added in a pause or in the render stage waits for it. A finger's own motion never does (which motion does: "Cursor capture"); a look area on a canvas (`UITouchLookComponent`) does, by `AddMouseMovement`, and `SetInjectedAxis` leaves it alone.
- Held state is per physical input and holder (the keyboard apart from the control API, the mouse apart from each finger and from the synthesized touch, each gamepad), so one release does not drop another. All gamepads feed the same actions.
- `ActionEvent` is emitted when an action goes from up to down: not for a second input of a held one, not on release. Poll `IsDown` for the held state.
- A feed changes the state first and emits after, so a handler may feed, release or rebuild the map. The map applies no gate: whoever feeds it does.
- `SetInjectedAction`, `PressAction` and `SetInjectedAxis` work by name, beside the bindings.
- **On-screen controls** hold by name per pointer (`SetPointerAction`, `SetPointerAxis`), apart from the bindings and the injected state, so a client's release never drops a finger's. A pointer's holds end by `ReleasePointer`, by its left up in `SetMouseButton` (every lifted or cancelled finger gets there, so a control that lost track of it leaves nothing stuck), by `ReleaseAll` and, all at once, by a change of the active scene. A control releases its own through `InputPointerHold`.
- Scripts poll it as the global `input` (`LuauHost/CLAUDE.md`, "Script API").

**The doors.** A key goes through `DispatchKeyDown` / `DispatchKeyUp`: the text focus is asked first, then an Escape goes to `UIInput::DispatchBack()`, then the map, then `SDLEvents::KeyDownEvent`, so a handler of the raw key sees the new state. The mouse comes from `UIInput`: a down that nobody consumed (not while the scenes are edited) and every up, so a click on a button fires no binding.

A game press the editor viewport gives up on (a pause, no picture to point at) is released at a point off the output (`ViewportPointer::Release`): its holder and app code hear the up, so nothing stays held, and nothing is clicked.

**The control API** (`InputMapControl.h`: `key_down`, `key_up`, `input_action`, `mouse_move`, `input_state`; `InputSequenceControl.h`: `input_play`) takes the key door as a holder of its own, so a client's release never drops a person's key. `mouse_move` adds to the mouse axes whether or not the cursor is captured, as other injected input does. A press is refused while the scenes are edited, a release never, and no pause gates either: the manual clock is one.

**The gates** are the feeder's. The provider drops presses while the game is paused, the scenes are edited or ImGui has the device, but every release of a key, a mouse button or a finger still reaches the map, and one of a press the provider itself dispatched ends its capture (`UIInput::CancelPress`: an up off the output), so nothing stays down or held. A gamepad is gated by the pause and the editing only, not by ImGui's capture: its releases pass too, and an axis motion under the gate puts that axis to rest. `PlaySession::Stop()` releases all. A control API click is not gated by a pause. In the editor the focused Viewport window gives its keys to a playing game (`ViewportWidget`): no ImGui navigation there while the scenes play and are not paused.

## Watching the input

`IInputObserver` (`InputObserver.h`) sees the doors above without taking anything: `UIInput::SetObserver` (the text focus too) and `InputMap::SetObserver` (the keys of `InputSource::Device` and every mouse movement). Each door calls it before the input acts, and costs a null check without one. It does not know who feeds: one that wants a person's input asks `ControlService::IsInCall()`. Its one user is the scenario recorder.

## Cursor capture

`CursorCapture` (`CoreManager::GetCursorCapture()`) is the state of mouse look: the game asks (`Request`), whoever shows it grants (`SetGranted`), the window has the focus, and it is **in effect** while all three hold and the game gets input (`PlaySession::DropsGameInput`). A pause, a lost focus and a withdrawn grant suspend it and keep the request, so a game that asked once goes on after them; `Stop` and a restart of the run drop the request. A scene switch does not: the game releases before it shows a menu.

It only holds the state. `SDLEventsProvider` puts the focused window into SDL's relative mouse mode (the cursor hidden and locked) after the events of each pass, the idle ones of the manual clock included, and takes back only a mode it set. While in effect:

- the motion of a mouse or pen feeds the mouse axes only: no UI and no app code sees it, and ImGui's capture is not asked;
- its buttons and wheel go through `UIInput` at `kOffTheOutput`, so no element under the frozen cursor is hit, a held press still gets its up (one the gates kept from the game, as the capturing click, gets none), and `InputMap` and app code hear them;
- a finger points as ever.

While requested and not in effect the motion feeds no axis (the view stands while the person has the cursor); with no request a motion `UIInput` did not consume does (drag to look around).

The editor's Viewport holds the grant (`SetGranted`): a left click on the image in the Play input mode gives it, and Escape, a pause, a lost focus, the Edit mode or an image off the screen take it, so a game that captures at Play never takes the cursor from a person at the toolbar or one watching an agent play. While captured it sets `ImGuiConfigFlags_NoMouse` and keeps ImGui's mouse capture, so the provider keeps a finger from the game. The Escape of `imgui_key` takes the grant as a person's does.

## The point click

`click_at` and `ui_click` move, press and release through `UIInput` with the pointer `kControlPointerId`, as a person does, and are refused while the scenes are edited (`FailClickWhileEditing`). "consumed" says whether a handler took the press; `UIInput::LastPressTaker()` names it (an identity to compare, it may be gone) and `ui_click` answers `takenBy` from it: `element` (its own canvas), `target` (a handler above it: `action` and `value` are empty, the element emitted nothing) or `none`.

`drag_at` goes the same door (its contract is in `InputControl.h`). No frame runs between its moves, so what reads the pointer only in `Update` sees the end point; a canvas follows a held element only by the motion's `state`, app code reads `xrel` / `yrel`.

## The wheel

`wheel_at` (`InputControl.h`) sends one wheel event through `UIInput` and no motion first: the event carries its own position, and a handler that needs the pointer there (a document) moves it itself.

## The ImGui control methods

`imgui_input` and `imgui_find` (`ImGuiInputControl.h`) drive and read the editor's ImGui. Their contract, the units behind them (`ImGuiItemIndex`, `ImGuiInputEvents`) and the traps: `.claude/rules/control-imgui-api.md`.

## Rules

- Register and unregister inside a handler are safe: a registration joins after the dispatch in progress, an unregistered handler is not called again, not even by that dispatch, and is never called to leave. A handler that unregisters itself while answering `true` starts no capture.
- **A dispatch allocates nothing:** no container per event; `PointerTracker` holds `kMaxEntries` captures and hovers inline (a further one is refused and the dispatcher then simply holds nothing).
- `ActionsLibrary` (`CoreManager::GetActionsLibrary()`) is the one list of action names: a component that emits actions adds its own to it, and the editor's action pickers offer what it holds.
