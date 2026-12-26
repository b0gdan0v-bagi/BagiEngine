# Input actions

You will make a click do something with no C++: a round pad on a scene that, when pressed, sends the name `Pop`, and a burst of sparks that waits for that name. Then you will make a key and a gamepad button send the same name, read the few lines of C++ that listen to it, see an answer written in data instead, and press the pad from a Python script. Every block below is an excerpt of a real file: the example folder `docs/guide/examples/input-actions/`, the demo's own source, or a file that a test runs.

You need the build from [Run the demo](run-the-demo.md). The first half is data.

## What an action is

An **action** is a name. A press, a toggle or a slider sends it; whoever wants it listens for it. The sender knows nobody, and the listener knows no sender. That is the point: a button on the screen, a click on a node and a script can all make the same thing happen, because they all send the same name, and a screen holds no app state of its own, since it only says "the player asked for `Pop`" and the app decides what that means.

The name travels as an `InputEvents::ActionEvent`, with two texts: the `action` and a `value` (empty for a plain press; a toggle sends `true` or `false`, a slider the number under the pointer, a choice the option picked).

## Make a click do something without C++

Copy the example into a folder of your own and give that folder to the demo:

<!-- command -->
```bash
mkdir -p $HOME/bagi-input
cp -r docs/guide/examples/input-actions/config $HOME/bagi-input/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-input
```

![A dark background with the title Click the pad and a round purple ring in the middle](img/input-before.png)

(The pictures of this page are taken with `python3 tools/docs/guide_shots.py --only input-before,input-clicked`.) The ring is the pad. Click it: sparks fly out of it, once per click. A click beside the ring does nothing.

![The same scene a moment after a click: gold stars spread out of the ring](img/input-clicked.png)

Two nodes make this, and they do not know each other. The pad is a node with a `ClickableComponent`; the emitter is a node with a `ParticleEmitterComponent`. They meet only in the name:

<!-- source: docs/guide/examples/input-actions/config/SceneConfig.xml -->
```xml
<component type="ClickableComponent" actionName="Pop" shape="Ellipse" />
...
<component type="ParticleEmitterComponent" playOnStart="false" burstAction="Pop">
```

`actionName` is what the pad sends when it is pressed, and `shape="Ellipse"` makes the round part of the ring the only part that takes the press (the default is the whole rect, corners included). `burstAction` is the name the emitter waits for: when it comes, the emitter fires its burst at the middle of its node. `playOnStart="false"` keeps it quiet until then. Change both words to `Boom` and it works the same; change only one and the click does nothing, and nothing says why, so check the two spellings first when a click does not answer.

Other components listen by name too: an `AudioSourceComponent` has a `playAction` that plays its clip. Give it the same name and the click makes a sound as well, with no change to the pad.

## What else sends an action

A `ClickableComponent` is for a node of the scene. A button, a toggle or a slider of a UI screen sends an action the same way, from its `action` field. The demo's panel has all three, in `tools/demo/config/SceneConfig.xml`:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="UIInputClicker" action="DemoBurst" />
...
<component type="UIToggleComponent" bind="demoAnimate" action="DemoAnimate" />
...
<component type="UISliderComponent" bind="demoEmission" action="DemoEmission" minValue="0" maxValue="120" step="5" partShape="Round" />
```

The button sends `DemoBurst` with an empty value. The toggle sends `DemoAnimate` with `true` or `false`, the opposite of what it shows now. The slider sends `DemoEmission` with the number under the pointer, snapped to `step`. A group of choices (a row of segments, or a dropdown) sends one action and the `value` of the option picked.

A widget owns no state: it does not remember that the toggle is on. The app does, and it writes the answer into a variable (`bind` names it) that the widget reads. So the screen cannot disagree with the app: if the app refuses the change, the widget stays where it was. The demo's panel is the real case, and the next two sections show who answers it.

## Keys and a gamepad

A key or a gamepad button sends the same name as the pad, with a file and no C++. The file is `config/InputActions.xml`, and the example has one. It is in your copy already, so start the demo as above, press Space, or `a` on a gamepad, and the sparks fly:

<!-- source: docs/guide/examples/input-actions/config/InputActions.xml -->
```xml
<item action="Pop" key="Space" />
<item action="Pop" button="a" />
```

A row is one **action** and one source: a `key` (the name of a place on a US keyboard, so it works in any layout), a `mouse` button (`left`, `right`, `middle`), a gamepad `button`, or a `gamepadAxis` with a `threshold`. Several rows may name one action. The emitter did not change: it still waits for `Pop`, and does not know who sent it.

Your file replaces the engine's whole. The engine's own has `Jump` (Space, gamepad `a`), `MoveX` and `MoveY` (arrows, A/D and W/S, the d-pad, the left stick), `LookX` and `LookY` (the mouse, below), so with this example they are gone. Keep the rows you still want.

A press is one `ActionEvent`, at the moment the action goes down. To know whether it is still held, or how far a stick is pushed, a script asks: `input:down("Pop")` is true while the key or the button is held, and `input:axis` gives a number from -1 to 1 for an axis, such as `MoveX` of the engine's file. An axis has its own rows, in `<axes>`: a pair of keys or buttons, a `gamepadAxis`, or the movement of the mouse (below). In C++ the same two questions are `IsDown` and `GetAxis` of `CoreManager::GetInputMap()`.

A Python script presses a key with `key_down` and lets go with `key_up`. Each answers the actions and axes the key is bound to, with whatever else is held at that moment, so you can check a binding with no hands. `input_state` answers the whole map:

<!-- source: docs/guide/scripts/input_actions.py -->
```python
held = session.call("key_down", {"key": "Space"})
print("held:", held["actions"])
...
released = session.call("key_up", {"key": "Space"})
print("released:", released["actions"])
...
session.step(40, FRAME_SECONDS)
```

<!-- illustration: what the script prints -->
```text
held: [{'down': True, 'name': 'Pop'}]
released: [{'down': False, 'name': 'Pop'}]
```

The whole script, `docs/guide/scripts/input_actions.py`, starts the demo on a copy of the example and checks that the sparks changed the picture. `input_action` presses an action by its name with no key, the way to test what a gamepad does when you have none.

## Look around with the mouse

An axis can also be the movement of the mouse. The engine's file has two:

<!-- source: config/InputActions.xml -->
```xml
<item axis="LookX" mouse="x" />
<item axis="LookY" mouse="y" />
```

Such an axis reads how far the mouse moved in the last frame, in the units of the window. It does not stop at 1, and you do not multiply it by the frame time: a longer frame already has more movement in it. `y` grows downwards. A `sensitivity` on the row multiplies the value, and a negative one turns it around. An axis takes mouse rows or other rows, not both, so a stick that looks around is another axis.

A game that looks around also wants the cursor out of the way. A script asks with `input:captureCursor()` and gives it back with `input:releaseCursor()`; C++ calls `Request` of `CoreManager::GetCursorCapture()`. The cursor is then hidden and locked while the game plays and its window has the focus. A pause or a switch to another program only suspends it. In the editor the cursor stays yours until you click the Viewport in Play, and Escape takes it back. In a browser it takes a click too. While it is captured a click hits no button of a screen, so release the cursor before you show a menu. A Python script moves the mouse with `mouse_move` (`dx`, `dy`), the way to test a look with no hands.

## Touch controls

A phone has no keys and no mouse. Three parts of a UI screen stand in for them: a stick feeds two axes, a button holds an action, and a look area turns a dragged finger into mouse movement. They use the names of `InputActions.xml`, so a script does not change: `input:axis("MoveX")`, `input:down("Jump")` and `input:axis("LookX")` answer as they do for a key or a mouse, and the button sends `Jump` once as it goes down. Several fingers work at once, so one holds the stick while another turns the view and a third presses the button.

The folder `docs/guide/examples/touch-controls/` has all three on a screen of their own, on the engine's `MoveX`, `MoveY`, `Jump`, `LookX` and `LookY`. Its sparks are the ones from the start of this page, now waiting for `Jump`:

<!-- source: docs/guide/examples/touch-controls/config/SceneConfig.xml -->
```xml
<component type="UICanvasComponent" showOn="Touch" useSafeArea="true">
  <elements>
    <element type="UIElement" name="Look" anchor="TopRight" width="50%" height="100%">
      <components>
        <component type="UITouchLookComponent" />
      </components>
    </element>
    <element type="UIElement" name="Stick" anchor="BottomLeft" x="40" y="-40" width="220" height="220">
      <components>
        <component type="UITouchStickComponent" axisX="MoveX" axisY="MoveY" />
      </components>
    </element>
    <element type="UIElement" name="Jump" anchor="BottomRight" x="-60" y="-60" width="140" height="140" color="255,255,255,64" cornerRadius="70">
      <components>
        <component type="UITouchButtonComponent" action="Jump" />
      </components>
    </element>
  </elements>
</component>
```

`showOn="Touch"` keeps the screen off a desktop. It shows on a phone or a tablet, in a phone's browser, and on any machine once a finger has touched its window. The editor shows it while you edit, and in Play when you pick a phone in the size picker of the viewport. `useSafeArea` keeps the controls clear of a notch.

The stick's `deadzone` is the part around its centre that counts as no push. A finger that slides off a control still holds it, until it lifts.

A finger on its own gives no mouse movement, and a stick does not feed an axis of the mouse, such as `LookX` above. The look area does: a finger dragged over it moves every mouse axis, by the distance in the units of the screen's canvas. Its `sensitivity` multiplies that distance, and a negative one turns it around; the `sensitivity` of an axis row still applies. It draws nothing, unless you give its element a `color`. It comes first in the list, so the stick and the button are drawn above it and keep their own fingers. It also covers what is drawn below it, so a screen with buttons of its own goes on a higher `layer`.

To try the controls with a mouse, copy the example, write `showOn="Always"` in your copy, and start the demo on it. A click on the button bursts the sparks, and a drag on the stick moves its knob. A drag on the look area shows nothing, since nothing in the example reads `LookX`:

<!-- command -->
```bash
mkdir -p $HOME/bagi-touch
cp -r docs/guide/examples/touch-controls/config $HOME/bagi-touch/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-touch
```

## The same in C++

A component listens in `OnAttached`, with one line, and the handler gets the event. This is the demo's `DemoControlsComponent`, the part of the demo that answers the slider above:

<!-- source: tools/demo/src/Demo/Components/DemoControlsComponent.cpp -->
```cpp
SubscribeInScene<InputEvents::ActionEvent, &DemoControlsComponent::OnAction>(this);
...
void DemoControlsComponent::OnAction(const InputEvents::ActionEvent& e) {
    if (e.action == DemoNames::emissionAction) {
        const Optional<float> rate = UIText::ParseFiniteFloat(e.value.ToStringView());
        const auto emitter = FindEmitter();
        if (rate && emitter) {
            emitter->_effect.rate = *rate;
```

From `tools/demo/src/Demo/Components/DemoControlsComponent.cpp`; the engine's tests run it (`DemoControlsTest`, in `DemoTests`). The handler compares the action with a name it knows, checks the value (a slider's text is a number, so anything else is dropped), and writes the answer into the emitter; the component then tells `UIVars` the new rate, which the slider shows. Names are `PoolString`s, so a compare is one number against another.

`SubscribeInScene` and a plain `Subscribe` differ in one thing: an action is a global event, and a plain `Subscribe` hears it even while the component's scene is not the active one. `SubscribeInScene` skips the call then. Use it unless you mean to listen from a scene that is asleep.

The event comes in the first stage of the frame (`src/Modules/BECore/CLAUDE.md`, "Frame order and time"), from the mouse, the keys and the gamepads the engine has just read. A handler changes state and does not draw: drawing runs later in the same frame and reads what you set. The emitter above works the same way; it is a listener like yours.

## The same in data

An answer that only calls a method needs no C++. The demo answers its toggle with a file of its own. A node of the scene runs it:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="BindingsComponent" document="DemoBindings" />
```

`document` names the file `tools/demo/config/DemoBindings.xml`, without its folder and its ending. The file holds a **state machine**: a list of states, one of them current, and for each the events that lead out of it. This is the state in which the tweens run:

<!-- source: tools/demo/config/DemoBindings.xml -->
```xml
<state id="running">
  <enter><action call="ui.SetVar" args="'demoAnimate', 'true'"/></enter>
  <transitions>
    <transition to="stopped" on="ActionEvent" when="event.action == 'DemoAnimate' &amp;&amp; event.value == 'false'"/>
  </transitions>
</state>
```

Read it as a sentence: on entering, call `ui.SetVar`, which writes the variable that the toggle shows; when an `ActionEvent` comes whose action is `DemoAnimate` and whose value is `false`, go to `stopped`. The state `stopped` is the mirror of it. `ui` is an object of the engine that the file asks for in its first line, `event` is the event that just came, and `&amp;&amp;` is how XML writes `&&`.

A file like this may also hold plain bindings, "on this event, when this holds, call this method", and its calls may go to the active app or to a component of the scene, to any method that is marked as callable. The names of events, objects, methods and states are checked when the file is read: a misspelt one refuses the whole file with a message that says where. A text you compare with or pass on, such as `DemoAnimate`, is not. The full description is `src/Modules/BECore/Bindings/CLAUDE.md`.

Write C++ when the answer has to work something out, as the slider's does with its text.

## Raw input

The action is not the first thing that happens. A mouse press first goes to the things that can take it, topmost first: a UI screen, then a `ClickableComponent`. The first that wants it consumes it, and only a press that nobody consumed reaches app code, as a raw mouse event (`SDLEvents::MouseButtonDownEvent`, in output pixels). So a click on a button does not also hit the board under it. A `ClickableComponent` with `blocksInput="true"` and no `actionName` is a shield: it takes the press and sends nothing, to keep what is drawn below it from reacting.

The same rule holds for a `mouse` row of `InputActions.xml`: it acts only when nothing on the screen took the click.

A key is raw too. It goes to the text field that has the keyboard, if one has it. Otherwise the engine looks it up in `InputActions.xml`, sends the actions it is bound to, and then the key itself as `SDLEvents::KeyDownEvent`. Listen by name where you can, so that a player's gamepad works too. Keep the raw key for what has no name in the file, such as a shortcut of your own that reads which key it was.

## Press it from a script

A script reaches the same door as the mouse. `click_at` presses a point, and takes the same path as a person's click: the pad takes it, and the action goes out. Start the demo on your copy with the manual clock, click on the pad and beside it, and look at what the app answers:

<!-- illustration: a script that exists in no file; it is the Python session of tools/control (the control API calls step, click_at and screenshot) -->
```python
import os
import sys

sys.path.insert(0, "tools/control")
from bagi_session import AppSession

session = AppSession()
try:
    session.launch(exe="build/macos-debug/bin/BagiDemo", extra=["--catalog"], content_overlay=os.path.expanduser("~/bagi-input"))
    session.step(5, 0.016)
    for x, y in ((640, 360), (200, 600)):
        reply = session.call("click_at", {"x": x, "y": y, "space": "scene"})
        print((x, y), "consumed:", reply["consumed"])
    session.step(40, 0.016)
    png, size = session.screenshot()
    with open(os.path.expanduser("~/bagi-input/after-click.png"), "wb") as file:
        file.write(png)
    print("picture", size["width"], "x", size["height"])
finally:
    session.close()
```

Run it from the root of the repository with `python3`, with the example unchanged in your copy. It prints:

<!-- illustration: what the script prints -->
```text
(640, 360) consumed: True
(200, 600) consumed: False
picture 1024 x 576
```

`space` is `scene` (the units of the scene file) or `output` (pixels of the window). `consumed` says whether something took the press: the pad did, the empty sky did not. The picture `after-click.png` in your folder has the sparks of the first click: the burst flies during the `step` that follows it, because the app moves only when you step it.

A UI element has a call of its own that needs no coordinates, `ui_click`, which presses an element by its name and answers with the action it sent. On the demo's panel:

<!-- illustration: a script that exists in no file; the same session on the demo itself, with no overlay -->
```python
import sys

sys.path.insert(0, "tools/control")
from bagi_session import AppSession

session = AppSession()
try:
    session.launch(exe="build/macos-debug/bin/BagiDemo", extra=["--catalog"])
    session.step(5, 0.016)
    reply = session.call("ui_click", {"name": "Burst"})
    print(reply["action"], repr(reply["value"]), reply["takenBy"])
    session.step(1, 0.016)
finally:
    session.close()
```

<!-- illustration: what the script prints -->
```text
DemoBurst '' element
```

`takenBy` says who took the press: `element` (the element itself), `target` (something drawn above it, a `ClickableComponent`, took it, and the element sent nothing) or `none`. The app's own `perform_action` is another thing: it is the call of an app that has registered its actions with the control API (`IControllableApp`), and it does not go through the mouse at all. For a scene or a screen, `click_at` and `ui_click` are the calls.

## A 3D object

A node of a 3D scene is clicked with a `Clickable3DComponent`. It has an `actionName` like the pad, and the node's mesh is what you press: there is no shape to set. The cube of the engine's stress program has one:

<!-- source: tools/stress/config/SceneConfig.xml -->
```xml
<component type="MeshRendererComponent" shape="RoundedBox" radius="0.2">
...
<component type="Clickable3DComponent" actionName="StressCubeClick" />
```

The press goes to the mesh that is nearest to the camera under the pointer. A mesh in front covers what is behind it, even one that sends nothing. Everything 2D is drawn over the 3D, so a UI screen or a `ClickableComponent` there takes the press first. One component on a parent node serves all the meshes below it. A model from a `.glb` file is pressed like a mesh ([An animated 3D model](animated-model.md)). The stress program does not listen for `StressCubeClick`, so a click on its cube changes nothing you can see; your component listens for the name as shown above.

A script does not have to know where the node is on the screen. `scene_click` takes the node's path or id, finds a point where the node shows and presses it. On `BagiStress` started with `--stress-scene=cube`, after a `step`, `session.call("scene_click", {"node": "Field"})` answers with `takenBy` `node`: the cube's component took the press. `other` means something drawn above took it, and `none` that nobody did. A node that shows nowhere is refused with `not_clickable`, and the message says why: hidden, off the screen, or covered by which node. `click_at` with a pixel of the window works on 3D too.

## What you did

You made a pad send a name and an emitter listen for it, in two nodes and two words, and saw that a press beside the pad sends nothing. You read what else sends a name (a button, a toggle, a slider, a choice), why a widget holds no state, how a key or a gamepad button sends the same name, how a component listens in C++, how a file in data answers instead, and where raw mouse and key events fit. You pressed the pad from a script.

Next: [A save](save-game.md), how an app writes what the player did to a file and reads it back.
