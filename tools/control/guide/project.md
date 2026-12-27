# A small app from data alone

The program `BagiPlayer` runs a project folder: no C++. `guide()` lists whether it is built here; launch_app takes it as `app="BagiPlayer"`. What the folder and `project.xml` hold, and what another version of them does: guide("format").

## The folder

project_new(folder, name) makes it, since no other tool creates a content file:

- `project.xml`: the name of the app and `startScene`, the scene it starts with.
- `config/SceneConfig.xml`: the scenes, `["Main"]` unless `scenes` says more. Each has a node `Screen` with an empty UI canvas and a node `Bindings` that runs the bindings document.
- `config/AppBindings.xml`: the bindings document, with no rule yet; its context declares `ui` (the UI variables) and `app`, the roots a rule calls.

Keep what assets are made from, generator scripts and `.blend` files, in `sources/` at the top of the folder: no export takes it, and a send and the restore points do.

project_new(folder, name, template=...) starts from a ready project instead, which is also the place to see how a script plays an app:

- `empty`: what project_new makes without a template.
- `lanterns`: Lantern Row, a puzzle of lanterns and buttons; a UI canvas driven by one script.
- `rain-barrel`: Rain Barrel, a barrel moved under falling drops; a script that moves scene nodes each step.
- `echo-bells`: Echo Bells, a sequence of lit bells to repeat; a script that keeps time.

## Rules

The bindings document holds the rules. Once the editor runs, doc_list_insert adds a rule (guide("bindings")); writing the file with your own file tool before launch_app is the other way. This one sets the variable that a text of the screen shows, when a button emits the action `Greet`; guide("bindings") has the grammar.

<!-- include: tools/control/guide/project-bindings.xml -->

## Rules that compute

A bindings rule calls a method when an event happens: enough to set a text, show a canvas or switch a scene. What has to remember or work something out (a count, a score, turns, an opponent) is a Luau script, with no C++. script_write makes the file under `assets/`, and a `ScriptComponent` whose field `script` names it runs it on its node while the app plays. Give each thing that acts on its own a node (it takes several `ScriptComponent`s, one per side of it), and a rule of the whole app a node of its own. A script switches scenes by the method `ShowSceneNamed` of the root `app`. guide("scripts") says how a script runs and how to test one, and `script_guide()` lists what this app's scripts can reach.

## Steps

Make the folder, write the document above into it as `config/AppBindings.xml`, then build the screen in the editor and play it. Scenes are changed with the tools only, never by writing their XML. A script on the node `Screen` counts the presses of the button and writes the count on it.

```python
project_new(folder="/absolute/path/MyApp", name="MyApp")
# now write config/AppBindings.xml of the folder
launch_app(preset="macos-debug", app="BagiPlayer", project="/absolute/path/MyApp", editor=True)

# a text that shows the variable `message`, empty until the rule sets it
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", type="UIElement")
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].name", value="Message")
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].style.anchor", value="Center")
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].style.y.value", value=-60)
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].style.width.value", value=640)
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].style.height.value", value=80)
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements[0].components", type="UITextComponent")
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].components[0].text", value="{message}")
scene_set(node="Screen", component="UICanvasComponent", path="elements[0].components[0].align", value="Center")

# a button: a box with a text and a clicker
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", type="UIElement")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].name", value="Greet")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].style.anchor", value="Center")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].style.y.value", value=60)
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].style.width.value", value=240)
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].style.height.value", value=72)
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].color.r", value=214)
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].color.a", value=255)
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements[1].components", type="UITextComponent")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].components[0].text", value="Greet")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].components[0].align", value="Center")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].components[0].verticalAlign", value="Center")
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements[1].components", type="UIInputClicker")
scene_set(node="Screen", component="UICanvasComponent", path="elements[1].components[1].action", value="Greet")

# a script on the node of the canvas counts the presses and writes the count on the button
script_write(path="assets/scripts/counter.luau", text="""local Counter = { greets = 0 }

function Counter:start()
    self.canvas = self:component("UICanvasComponent")
    self:on("ActionEvent", self.onAction)
end

function Counter:onAction(event)
    if event.action == "Greet" then
        self.greets += 1
        bagi.set(self.canvas, "elements[1].components[0].text", "Greets: " .. self.greets)
    end
end

return Counter
""")
scene_add_component(node="Screen", component="ScriptComponent")
scene_set(node="Screen", component="ScriptComponent", path="script", value="assets/scripts/counter.luau")

content_validate()
scene_save()

# play it
play()
step(frames=2)
ui_click(name="Greet")
step(frames=2)
ui_tree()  # the text of Message is what the rule set, the text of Greet is what the script counted
screenshot()
log_since(mark=0)  # a clean run: no warnings, no errors
script_log()  # what scripts printed, and their errors
stop()
```

## Screens and scenes

- The simplest way to several screens is one scene with a node per screen: give each a `UICanvasComponent`, set `visible` of the hidden ones to false, and switch them with rules that call `ui.SetCanvasVisible`.
- project_new(..., scenes=["Menu", "Level"]) makes several scenes; a rule with `call="app.ShowScene" args="'Level'"` switches them while the app plays.
- The editor edits the start scene only. To edit another scene: quit(), set `startScene` of the document `config:project` (doc_open(path="project.xml"), doc_set, doc_save) to it, launch_app again (the next launch reads it, so the restart stays), and set it back when done.

## Physics

One node of the scene holds `PhysicsWorld2DComponent`. A falling box is a node with the components of this file of the sample project; give your node the same with scene_add_component and scene_set (no tool creates such a node file). A floor is the same with `bodyType` of `RigidBodyComponent` set to `Static`.

<!-- include: tools/player/projects/sample/config/nodes/Crate.xml -->

## What needs C++

A component of your own, and actions and state for a client: say so to the person instead of working around it. Rules that compute need no C++: they are scripts (above).
