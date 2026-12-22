---
paths:
  - "src/Modules/BECore/UI/UIWindow*"
  - "tests/BECore/UIWindow*"
---

# Windows and pop-ups

`CoreManager::GetUIWindows()` (`UI/UIWindows.h`) holds which windows are open and which pop-ups wait; an element `UIWindowLayer` shows them. The module's contract: `src/Modules/BECore/UI/CLAUDE.md`.

## The model

A window is an id. `Open(id)` puts it on top (an open one is raised), `Close(id)` and `CloseTop()` take it off, `Enqueue(id, value)` queues a pop-up: it opens when no window that the queue opened is open, on top of whatever is, and its close brings the next. The same id may wait many times. `UIWindowOpenedEvent{window, value}` and `UIWindowClosedEvent{window}` (`Events/UIWindowEvents.h`) come after the model holds the change, in the order of the changes, so a handler may call back into the model.

- **The stack is global**: a scene switch keeps it, so a queued reward is not lost with the battle scene. An app calls `Clear()` (no events) when it leaves a screen; the editor's Stop does.
- A window is data only here. An id that no layer has a child for is open all the same and shows nowhere.

## Without code

- **A button:** `<component type="UIWindowButtonComponent" close="shop" open="details"/>`; a click closes `close`, then opens `open`, either may be left out. A disabled element does neither; the `action` of a clicker beside it is emitted as ever.
- **A binding** (the `ui` object): `ui.OpenWindow`, `ui.CloseWindow`, `ui.QueueWindow` (window, value), `ui.ClearWindows`; a rule hears the events by name:
  ```xml
  <binding on="ActionEvent" when="event.action == 'LevelWon'" call="ui.QueueWindow" args="'reward', 'gold'"/>
  <binding on="UIWindowClosedEvent" when="event.window == 'reward'" call="ui.Act" args="'NextLevel', ''"/>
  ```
- **HTML** (`ui-web.md`): `data-widget="windows"` is the layer, `data-open` and `data-close` the buttons:
  ```html
  <button id="openShop" data-open="shop">Shop</button>
  <div id="windows" data-widget="windows"><div id="shop" class="window"><button id="closeShop" data-close="shop">X</button></div></div>
  ```

## Back

Android Back, Escape and `ui_back` close the top window: `UIInput::DispatchBack()` asks the handlers, topmost first, and a canvas that takes input closes the open window drawn over the others it shows (`UICanvasLayout::FindTopWindow`). So a window that no canvas shows never takes a Back and keeps its queued value. A shown `modal` canvas with no window to close stops the walk: the Back closes nothing below it and goes to the app's handlers. While a canvas shows with its transition the Back is consumed and closes nothing.

- `AppLifecycle::OfferBack()` gives a focused text field the Back first (it loses the focus), then asks the UI before the app's Back handlers; `HandleBack()` also quits when nobody takes it, `ui_back` never does.
- Escape asks the UI only, after a focused text field had it; one that closed a window presses no action of `InputMap` and is no `KeyDownEvent`. `key_down` of the control API is such an Escape too.

## The layer

```xml
<element type="UIWindowLayer" name="Windows" anchor="Stretch" dimColor="0,0,0,160" dimFade="0.2">
  <children>
    <element type="UIPanel" name="shop" anchor="Center" width="600" height="400">
      <components><component type="UITransitionComponent" duration="0.2" scaleFrom="0.9"/></components>
    </element>
  </children>
</element>
```

- Each direct child is a window, its id the `name`; a closed one is hidden like the other pages of a `UIPages`, and an authored `visible="false"` (or a variant) still hides an open one. **The layer needs `anchor="Stretch"`**: the windows are laid out in its rect.
- A window shows and hides with its own `UITransitionComponent`; while it hides it keeps its place in the draw order and takes no input.
- **The dim** (`WindowDim`) is one element the layer owns, under the top shown window: it covers the canvas bounds, past the safe area, and takes the input of what is drawn before the layer and of the windows below. What is drawn after the layer stays live, so a HUD that must work over a window comes after it. `dimColor` may be a theme token; with no alpha it still takes the input.
- What gets covered (`UICanvasLayout::IsCovered`) loses its held press, hover, tooltip, scroll gesture, open dropdown and text focus at the next draw. Only the windows of its own canvas cover it: a field focused on a lower canvas keeps the keyboard when a window opens on an upper one.
- `preview` names a window that is shown while the scenes are edited and none of the layer is open: a closed window has no rect to see or to drag.
- The layer is arranged with the variants of the canvas, so it does not work inside an item of a list.
