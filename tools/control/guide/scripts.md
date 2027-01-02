# Scripts of this engine (Luau)

A script is a `.luau` file under `assets/` that returns a table, the class:

```lua
local Spin = { speed = 90 }   -- the class: defaults
function Spin:start() end
function Spin:update(dt) end
return Spin
```

The component `ScriptComponent` runs it on its node: its field `script` is the file's path, its field `error` (read only) the last error. A node holds as many `ScriptComponent`s as it needs, and behaviour lives with its node: give each thing that acts on its own a node, give each side of it (walking, health) a script of its own ("One object of several scripts"), and a rule of the whole game (the score, the turns, the end) a node of its own. Each component has its own instance, a table that reads the class: a write to `self` stays in the instance.

## When the engine calls what
<!-- keywords: luau, script hooks, start, update, stop, save, restore -->

All are optional.

- `start()`: at the first update of a playing scene. Nothing runs when a script is attached, so editing runs no script.
- `fixedUpdate(dt)`, then `update(dt)`: every frame after that, `dt` in seconds. Not while the component is disabled or its scene inactive. Which of the two the class has is asked once, after `start`.
- `stop()`: when a started instance leaves (the component is detached, `script` is written). It must not add, remove or move nodes: `spawn`, `clone` and `remove` are refused in it (`not_callable`). Quitting calls no `stop`.
- `save()` and `restore(state)`: keep state over a file change, and over `state_dump` / `state_load`. What the old `save` gives, a table, goes to the new `restore` after `start`; with neither, or on `nil`, it just starts. A dump takes plain data; its `save` may not spawn or remove. A load runs `restore` once every node stands and removes what it spawns. To outlive the program use `bagi.store` (recipe "Save a best score and settings").

## Its own node and others
<!-- keywords: script node, self, self:find, other node, component field, parent, children, world position -->

```lua
local Look = {}

function Look:start()
    local mine = self:component("TransformComponent")          -- of its node; nil when there is none
    local other = self:find("Board/Door", "TransformComponent") -- another node, by its path from the scene's root
    if mine and other then
        mine.x = other.x
    end
end

return Look
```

A component is an object: read and write its fields, call its methods with `:`. Keep it in `self` in `start` rather than asking every frame. Nodes themselves, new ones too: the recipe "Spawn and remove nodes".

`x`, `y`, `z` of a `TransformComponent` are local to the nearest node above that has one. `node:worldPosition()` is the place in the scene, a `vector`; `node:worldPosition(point)` that of a point of the node's box, counted from its top left corner. Both are `nil` without a transform. The parts of a thing need no numbered names: go down with `node:children()` and up with `node:parent()`.

```lua
local Fence = {}

function Fence:start()
    for _, part in self:node():children() do
        local at = part:worldPosition()
        if at and at.x > 500 then part.visible = false end
    end
end

return Fence
```

## One script, its own values on each node
<!-- keywords: script fields, declare, values, inspector, speed per node, rename a field, unused -->

The `fields` table of the class declares what each node can set; `self.speed` holds the node's value in every hook:

```lua
local Patrol = {
    fields = {
        speed = 80,   -- also a string, a boolean, vector.create(x, y, z)
        tint = { type = "color", default = "#ff8800" },
        range = { type = "number", default = 100, min = 0, max = 500, tooltip = "pixels" },
    },
}
function Patrol:update(dt) self:component("TransformComponent").x += self.speed * dt end
return Patrol
```

Put the script on two nodes and give one its own value, while editing or while it runs: `scene_set(node="Fast", component="ScriptComponent", path="values.speed", value=200)`. The other keeps the default. `scene_get` without `path` lists every field in `declared`. Of several scripts on a node, `index` (from 0, their order) picks one.

- The table is read, not run: write literals in the table the script returns. A bad field is left out; the component's `warning` says why.
- Give a number `min`, `max` and a `tooltip`: `declared` shows them to whoever fills the value. Measure a distance from the node's own place, not in scene coordinates ("Many objects of one kind").
- A field takes the place of a method of the same name, and `self.speed = v` in the script is never saved.
- A renamed, retyped or removed field keeps the stored value: `script_write` answers `warnings` with the node and the field. Set the value under the new name, then drop the old one: `scene_list_remove(node="Fast", component="ScriptComponent", path="values.unused", at=0)`.

## Fields that name nodes, and choices
<!-- keywords: node field, link a node, list of nodes, choice, options, self.door -->

A field can also name other nodes or be one of a few texts: `door = { type = "node" }`, `spots = { type = "nodes" }`, `mode = { type = "choice", options = { "walk", "fly" } }`. `scene_set` writes them the same way:

- a node: `scene_set(node="Button", component="ScriptComponent", path="values.door", value="Level/Door")`. The value is the node's path or its id (an integer of `scene_tree`), `""` clears it. A rename of the target keeps the link.
- a list: `scene_list_insert(node="Button", component="ScriptComponent", path="values.spots")` adds an empty element, `scene_set` with `path="values.spots[0]"` names its node, `scene_list_remove` takes it out.
- a choice: `path="values.mode"`, `value="fly"`.

A link that is unset or names no node is reported: by `content_validate`, the component's `warning`, and in Play an error line (`scriptErrors`) while the script goes on. One that may stay empty is `{ type = "node", optional = true }`.

In the script `self.door` is a node value, `nil` while it is empty or nothing has the id; `self.spots` is a list of node values from 1, without the missing ones; `self.mode` is the text. All are set before `start`. A target removed later stays a value, whose `:exists()` is false.

```lua
local Switch = {
    fields = { door = { type = "node" }, spots = { type = "nodes" }, mode = { type = "choice", options = { "walk", "fly" } } },
}

function Switch:update(dt)
    if self.door and self.door:exists() then
        for _, spot in self.spots do
            if spot:exists() then spot.visible = self.mode == "fly" end
        end
    end
end

return Switch
```

## A component that knows no names
<!-- keywords: reusable component, no names, missing link, assert, event.other, listen -->

A behaviour for any node: it asks its own node (`self:node()`, `self:component`), takes the others from its fields and from `event.node` / `event.other`, and tells what happened by `emit`. Say in `start` what is missing:

```lua
local Lever = { fields = { door = { type = "node" } } }

function Lever:start()
    assert(self.door, "Lever: set the field door")
    self.place = assert(self:component("TransformComponent"), "Lever: add a TransformComponent")
    self:on("ActionEvent", self.onAction)
    self:on("TouchEvent", self.onTouch)
end

function Lever:onAction(event)
    if event.node == self:node() then self:pull(event.node) end
end

function Lever:onTouch(event)
    if event.node == self:node() and event.began then self:pull(event.other) end
end

function Lever:pull(by)
    self.place.rotation = 45
    self.door.visible = false
    self:emit("pulled", self:node(), by)
end

return Lever
```

- A click (`RectComponent`, `ClickableComponent` with any `actionName`) or a touch (a collider with `reportContacts`) pulls it.
- Who cares writes `self:listen("pulled", self.onPulled)` and gets the lever and what pulled it.
- `assert` stops the instance with its text in `error` and `scriptErrors`. `self:node(path)`, `node:node(path)` and `self:component(type)` answer `nil` for what is not there.

## Many objects of one kind
<!-- keywords: copy an enemy, duplicate enemy, many enemies, patrol, count the dead -->

One script for the kind, each node its own values, no node named in it: a copy works with no code.

```lua
local Enemy = {
    way = 1,
    fields = {
        hp = { type = "number", default = 3, min = 1, max = 20, tooltip = "clicks it takes" },
        reach = { type = "number", default = 40, min = 0, max = 400, tooltip = "walks this far from its start" },
    },
}

function Enemy:start()
    self.place = assert(self:component("TransformComponent"), "Enemy: add a TransformComponent")
    self.home = self.place.x                 -- from its own place, so a copy anywhere behaves the same
    self:on("ActionEvent", self.onAction)
end

function Enemy:update(dt)
    self.place.x += self.way * 60 * dt
    if math.abs(self.place.x - self.home) >= self.reach then
        self.way = if self.place.x > self.home then -1 else 1
    end
end

function Enemy:onAction(event)
    if event.node ~= self:node() then return end
    self.hp -= 1
    if self.hp <= 0 then
        self:emit("died")
        self:node():remove()
    end
end

return Enemy
```

- The node has a `RectComponent` and a `ClickableComponent` with any `actionName`. `scene_duplicate_node(node="Enemy", count=3, step={"x": 90, "y": 0})` makes three more; then give one its own `values.hp`.
- The rule, on a node of its own, counts them by `self:listen("died", self.onDied)`, never by name.

## Spawn and remove nodes
<!-- keywords: spawn, remove, node, bullet, enemy, self:spawn, self:node -->

A bullet at each press of `Jump`, moved up and removed past the top:

```lua
local Gun = { speed = 600 }

function Gun:start()
    self.place = self:component("TransformComponent")
    self.bullets = {}
    self:on("ActionEvent", self.onAction)
end

function Gun:onAction(event)
    if event.action == "Jump" then
        local bullet = self:spawn("nodes/Bullet", "")   -- "": under the root
        local place = bullet:component("TransformComponent")
        place.x, place.y = self.place.x, self.place.y
        self.bullets[bullet] = place
    end
end

function Gun:update(dt)
    for bullet, place in self.bullets do
        if bullet:exists() then
            place.y -= self.speed * dt
            if place.y < 0 then bullet:remove() end
        else
            self.bullets[bullet] = nil
        end
    end
end

return Gun
```

- `self:spawn(file, parent, name?)` makes the node of the file `config/<file>.xml` (a node of the scene becomes one by the editor's New Node File: topic `nodefiles` of the editor's own server). The parent is a path from the root or a node; `self:node(path?)` gives one.
- A node has `:component(type)`, `:node(path)`, `:parent()`, `:children()`, `:worldPosition(point?)`, `:exists()`, `:remove()`, and `name` (read only), `layer`, `visible`. A new one is there at once, its script starts at its first update, it is never saved.
- After `remove` scripts see it gone at once; it leaves before the next physics step or frame. A second `remove` does nothing. `stop` can neither spawn, clone nor remove.
- At most 4096 spawned nodes in a scene, children counted, and 1024 spawns and clones a frame (`limit_exceeded`).

## Many spawned nodes: clone and pool
<!-- keywords: clone, pool, template, many, visible, contact, enemy -->

`self:clone(source, parent, name?)` copies a node of the scene, such as a template:

```lua
local template = self:node("Template")
template.visible = false                  -- in start: not saved with the scene
local enemy = self:clone(template, "")    -- the copy is visible
```

A hidden node is not drawn and takes no click, but its scripts run and its body collides: keep it out of the way.

When nodes come and go every frame, or by thousands, reuse them instead:

```lua
-- self.free = {} in start
local enemy = table.remove(self.free) or self:spawn("nodes/Enemy", "")
enemy.visible = true
-- later, instead of enemy:remove(), after moving it aside
enemy.visible = false
table.insert(self.free, enemy)
```

Nodes of one file share its name. When a contact action must say which one was hit (`event.value` is that name), give each a name of its own, `"Enemy" .. n`, and find it with `self:node(event.value)` (a path, here under the root). Each new name spends a limited budget, so a pool keeps its names.

## Events
<!-- keywords: script events, self:on, ActionEvent, button action, handler -->

`self:on(name, handler)` calls `handler(self, event)` on each global event of that name; `self:on(object, member, handler)` on an event member of an object. `event` is a new table of the event's fields. Subscribe in `start`. A handler is called while the component is enabled and its scene active; an event that comes otherwise is lost. These are the events of the engine and of objects; what one script tells another is `self:listen` and `self:emit` ("Scripts that talk").

A button sends `ActionEvent`, and `event.action` is the action name the button was given (read it from the button's canvas with `scene_get`; do not guess it).

`event.node` is the node that sent the action, so one script can tell which of several clickable nodes was pressed without a name for each: the clickable node, the collider's node for a contact action (`enterAction` and its kin), the board's node for a gesture, and for a button on a screen the node of its canvas. It is `nil` for a key, a binding and an action sent by a client.

```lua
function Door:onAction(event)
    if event.node == self:node() then self:open() end
end
```

A key or a gamepad button that the app maps to an action sends the same event (recipe "Keyboard input"). A script hears no raw key and no swipe: of the input, only these actions and `BackEvent` ("Sound, themes, Back").

Touches of colliders come as `TouchEvent` (recipe "Touches between colliders").

## Touches between colliders
<!-- keywords: TouchEvent, touch, collider, contact, reportContacts, sensor, trigger, collision -->

Physics sends `TouchEvent` when a touch begins and when it ends, for each collider that has `reportContacts` on (without it a script hears nothing of that collider). `event.node` is the node of that collider, `event.other` of what it touches, `event.body` and `event.otherBody` the nodes of their bodies, all node values; `event.began` is false at the end, `event.sensor` says that one of the two is a sensor. It is one event for every collider, so keep those of your own node:

```lua
function Coin:start() self:on("TouchEvent", self.onTouch) end

function Coin:onTouch(event)
    if event.node == self:node() and event.began and event.other.name == "Player" then
        self:node():remove()
    end
end
```

A touch also ends when the other side is removed: then `event.other:exists()` is false, and the value equals the one the begin gave.

## Scripts that talk
<!-- keywords: emit, listen, node:call, several scripts, split, message between scripts -->

Two ways for the scripts of a scene to reach each other:

```lua
self:listen("scored", self.onScored)         -- in start; the handler gets self, then what was sent
self:emit("scored", 5)                       -- to every listener of the name, its own too, at once
local left = self:node("Chest"):call("take", 1)   -- a function of a script of that node
self:node("Chest"):callScript("assets/scripts/lock.luau", "open")  -- of the script that runs that file
```

- `emit` says that something happened: the sender knows no listener and gets no answer. Use it when who cares may change.
- `node:call` asks one node you know to do or to tell something (of several scripts, the first in node order that has the function), and returns all its results. A target not started yet is started first; an error inside it reaches the caller as `script_error`.
- Scripts of different nodes start in no order to count on, and one not started yet hears nothing: listen in `start`, and do not emit from it.
- What is sent is passed as it is, a table by reference.

## One object of several scripts
<!-- keywords: several scripts on one node, split a script, health, damage on touch, callScript -->

Each `ScriptComponent` of a node has its own file, values, instance, `error` and `enabled`. They `start` and update in their order on the node (`scene_move_component` changes it). In one of them `self:component("ScriptComponent")` is itself, `self:node():call(name)` asks the first that has the function, `self:node():callScript(file, name)` the one that runs the file. A knight that walks, has health and is hurt by spikes:

```lua
local Walk = { fields = { speed = 150 } }   -- assets/scripts/walk.luau
function Walk:start() self.body, self.way = self:component("RigidBodyComponent"), 1 end
function Walk:fixedUpdate() self.body.linearVelocity = vector.create(self.way * self.speed, 0, 0) end
function Walk:turn() self.way = -self.way end
return Walk
```

```lua
local Health = { fields = { max = 100 } }   -- assets/scripts/health.luau
function Health:start() self.hp = self.max end
function Health:take(amount)
    self.hp -= amount
    if self.hp <= 0 then self:node():remove() end
end
return Health
```

```lua
local Hurt = { fields = { damage = 10 } }   -- assets/scripts/hurt.luau
function Hurt:start() self:on("TouchEvent", self.onTouch) end
function Hurt:onTouch(event)
    if event.node == self:node() and event.began and event.other.name == "Spikes" then
        self:node():callScript("assets/scripts/walk.luau", "turn")
        self:node():call("take", self.damage)
    end
end
return Hurt
```

## One object of several scripts: the node
<!-- keywords: several ScriptComponent, scene_add_node components, values by index, script order -->

After `script_write` of the three files of "One object of several scripts", in a project with no physics world yet:

```python
scene_add_node(name="World", components=[{"type": "PhysicsWorld2DComponent"}])
scene_add_node(name="Knight", components=[
    {"type": "TransformComponent", "x": 300, "y": 300}, {"type": "RectComponent", "width": 64, "height": 64},
    {"type": "QuadRendererComponent"},
    {"type": "RigidBodyComponent", "bodyType": "Dynamic", "gravityScale": 0, "fixedRotation": True},
    {"type": "BoxColliderComponent", "reportContacts": True},
    {"type": "ScriptComponent", "script": "assets/scripts/walk.luau"},
    {"type": "ScriptComponent", "script": "assets/scripts/health.luau"},
    {"type": "ScriptComponent", "script": "assets/scripts/hurt.luau"}])
scene_set(node="Knight", component="ScriptComponent", index=1, path="values.max", value=30)
for x in (100, 600):
    scene_add_node(name="Spikes", components=[
        {"type": "TransformComponent", "x": x, "y": 300}, {"type": "RectComponent", "width": 32, "height": 64},
        {"type": "RigidBodyComponent", "bodyType": "Static"}, {"type": "BoxColliderComponent", "sensor": True}])
play()
step(frames=150)
script_state(node="Knight", index=1)    # hp 20: hurt once, walking back
stop()
```

`scene_add_component` puts one more script after those that are there, and `scene_remove_component` takes the one its `index` names.

## A UI element by name
<!-- keywords: element, label, self:element, node:element, set a text, hud -->

```lua
local total = self:node("Screen"):element("Total")   -- self:element(name): the canvas of its own node
total.opacity = 0.5
total:component("UITextComponent").text = "12"       -- nil for a component it has not
bagi.set(total, "style.visible", false)
```

The element is the first of that name on the canvas of the node, `nil` when there is none; the items of a list are not found. It can be kept in `self` in `start`; one that left the screen is `stale_handle`.

`canvas:SetRegion("table", { x = 0, y = 0, w = 200, h = 100 })` publishes a rect, in canvas units, for the elements whose `region` is that name; `canvas:RemoveRegion("table")` and `canvas:ClearRegions()` take regions back. No field holds them and no save keeps them.

## A game of several scripts: the mine
<!-- keywords: example game, one script on several nodes, mine, fields -->

Two mines and a score: one script runs on both mines, each with its own values. Write it with `script_write(path="assets/scripts/mine.luau", text=...)`, before a node names it:

```lua
local Mine = { fields = { action = "Gold", worth = 1 } }

function Mine:start()
    self.dug = 0
    self:on("ActionEvent", self.onAction)
end

function Mine:onAction(event)
    if event.action == self.action then
        self.dug += 1
        self:emit("mined", self.action, self.worth)   -- says what it is: no listener knows it by name
    end
end

return Mine
```

## A game of several scripts: the score
<!-- keywords: example game, score keeper, rule of the game, total on screen -->

The rule of the whole game, on a node of its own; its field `screen` names the node of the canvas. Write it with `script_write(path="assets/scripts/score.luau", text=...)`:

```lua
local Score = { total = 0, fields = { screen = { type = "node" } } }

function Score:start()
    assert(self.screen, "Score: set the field screen")
    self.label = self.screen:element("Total"):component("UITextComponent")
    self.counts = {}
    self:listen("mined", self.onMined)
end

function Score:onMined(kind, worth)
    self.total += worth
    self.counts[kind] = (self.counts[kind] or 0) + 1
    self.label.text = `Total {self.total}: {kind} {self.counts[kind]}`
end

return Score
```

## A game of several scripts: the nodes
<!-- keywords: example game, buttons, nodes with scripts, values per node -->

After both scripts, on a project whose canvas is the node `Screen`: a label, two buttons and the three nodes. `Gold` keeps the default values, `Gem` has its own.

```python
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value={"type": "UIElement", "name": "Total", "anchor": "Center", "y": "-120", "width": "600", "height": "64", "components": [{"type": "UITextComponent", "text": "Total 0", "align": "Center"}]})
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value={"type": "UIElement", "name": "DigGold", "anchor": "Center", "x": "-160", "width": "280", "height": "64", "components": [{"type": "UIInputClicker", "action": "Gold"}, {"type": "UITextComponent", "text": "Gold"}]})
scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value={"type": "UIElement", "name": "DigGem", "anchor": "Center", "x": "160", "width": "280", "height": "64", "components": [{"type": "UIInputClicker", "action": "Gem"}, {"type": "UITextComponent", "text": "Gem"}]})
scene_add_node(name="Score")
scene_add_component(node="Score", component="ScriptComponent")
scene_set(node="Score", component="ScriptComponent", path="script", value="assets/scripts/score.luau")
scene_set(node="Score", component="ScriptComponent", path="values.screen", value="Screen")
scene_add_node(name="Gold")
scene_add_component(node="Gold", component="ScriptComponent")
scene_set(node="Gold", component="ScriptComponent", path="script", value="assets/scripts/mine.luau")
scene_add_node(name="Gem")
scene_add_component(node="Gem", component="ScriptComponent")
scene_set(node="Gem", component="ScriptComponent", path="script", value="assets/scripts/mine.luau")
scene_set(node="Gem", component="ScriptComponent", path="values.action", value="Gem")
scene_set(node="Gem", component="ScriptComponent", path="values.worth", value=5)
```

## UI variables
<!-- keywords: bagi.vars, variables, text field, toggle, slider, bind -->

A text on the screen shows `{name}` and a control holds `bind="name"`: both read a UI variable, which a script reads and writes.

```lua
local name = bagi.vars.get("name", "")     -- the default when nobody set it, else nil
bagi.vars.set("volume", 7.5)               -- a text, a number or a boolean; nil removes
```

A value is a text: `get` gives `"true"` or `"7.5"`, so compare with a text or use `tonumber`. A text field writes its variable itself; a toggle and a slider only show it, so answer their `ActionEvent` with `bagi.vars.set(..., event.value)`. A variable lasts until Play stops. At most 4096 variables: past it a new name is `limit_exceeded` until one is removed with nil.

## Values of a calculation sheet
<!-- keywords: bagi.sheet, calculation sheet, sheet value, limit, margin, factor, formula with units -->

A script reads a row of a calculation sheet (`config/<Sheet>.xml`, topic `content`, "Make a calculation sheet") by its name `<Sheet>.<name>`, as a number in the row's unit. Here the sheet is `Press`:

```lua
local Check = {}

function Check:start()
    local check = bagi.sheet.check("Press.torque")   -- ok, and max and min: bound, margin, ok, factor
    print("torque", bagi.sheet.get("Press.torque"), check.ok)
end

return Check
```

`script_write(path="assets/scripts/sheet_check.luau", text=...)`, then `scene_add_node(name="SheetCheck", components=[{"type": "ScriptComponent", "script": "assets/scripts/sheet_check.luau"}])`. `play(paused=True)`, `step(frames=2)`, `script_log(mark=0)` shows the line, `stop()`.

An unknown name, and a sheet with an error, raise `not_found` with the reason: never `nil`. Read again after a change of the sheet rather than keeping the number in a constant. A text on the screen shows `{sheet.Press.torque}` with no script.

## Hide, disable and choose in a script
<!-- keywords: hide element, disable button, script ui state, UISegmented, choice, key on a button -->

The elements of a canvas are named by their place in the tree:

```lua
local Menu = {}

function Menu:start()
    local canvas = self:component("UICanvasComponent")
    bagi.set(canvas, "elements[0].style.visible", false)        -- hidden; canvas.visible = false hides the screen
    bagi.set(canvas, "elements[1].components[1].disabled", true) -- the button's UIInputClicker
    bagi.vars.set("level", "easy")                              -- the choice a UISegmented with bind="level" shows
    self:on("ActionEvent", self.onAction)
end

function Menu:onAction(event)
    if event.action == "Level" then
        bagi.vars.set("level", event.value)
    end
end

return Menu
```

A key that `config/InputActions.xml` maps to a button's `action` sends the same event, with an empty `value`, also when the button is hidden or disabled.

## Keyboard input
<!-- keywords: keyboard, key, gamepad, stick, input:down, input:axis, InputActions, move with arrows -->

`config/InputActions.xml` of the app maps keys, mouse buttons and gamepads to **actions** (down or up) and **axes** (-1 to 1; not a mouse axis: "Mouse look"). Scripts know only the names, so a key, a gamepad and a touch control are alike.

- A press: `ActionEvent` with `event.action`, once when the action goes down. There is no release event.
- A held action: `input:down("Jump")`, true while something holds it (a click button only sends the press; a touch one holds: "Touch controls").
- An axis: `input:axis("MoveX")`, in `update`. `y` grows downwards.
- A name the map does not have is the error `not_found`; `script_guide()` lists this app's names.

```lua
local Walk = { speed = 200 }

function Walk:start()
    self.place = self:component("TransformComponent")
    self:on("ActionEvent", self.onAction)
end

function Walk:update(dt)
    self.place.x += input:axis("MoveX") * self.speed * dt
end

function Walk:onAction(event)
    if event.action == "Jump" then
        print("jump")
    end
end

return Walk
```

An app with no file of its own has the engine's: `MoveX` and `MoveY` (arrows, A/D and W/S, the d-pad, the left stick), `LookX`, `LookY` (mouse) and `Jump` (Space, gamepad `a`). The app's file replaces it whole:

```xml
<?xml version="1.0" encoding="utf-8"?>
<root>
  <actions>
    <item action="Fire" key="Space"/>
    <item action="Fire" mouse="left"/>
    <item action="Fire" button="a"/>
  </actions>
  <axes>
    <item axis="Steer" negativeKey="Left" positiveKey="Right"/>
    <item axis="Steer" negativeButton="dpleft" positiveButton="dpright"/>
    <item axis="Steer" gamepadAxis="leftx" deadzone="0.2"/>
  </axes>
</root>
```

A row has one source: `key` (SDL scancode name, a place on the keyboard), `mouse` (`left`, `right`, `middle`), `button` (SDL gamepad button name) or `gamepadAxis` (for an action with a `threshold`, whose sign is the direction). A click that a button takes fires no `mouse` binding. A bad row is logged and skipped.

## Mouse look
<!-- keywords: mouse look, camera, cursor, capture, look around, first person, LookX, sensitivity -->

A row `<item axis="LookX" mouse="x" sensitivity="1"/>` makes an axis of mouse movement: how far the mouse moved in the last frame, not -1 to 1; a negative `sensitivity` inverts it. The engine's file has `LookX` and `LookY` (+ is down). On a camera, or on the parent of one:

```lua
local Look = { yaw = 0, pitch = 0, degrees = 0.1 }

function Look:start()
    self.place = self:component("TransformComponent")
    input:captureCursor()
end

function Look:update()
    self.yaw -= input:axis("LookX") * self.degrees
    self.pitch = math.clamp(self.pitch - input:axis("LookY") * self.degrees, -80, 80)
    self.place.rotation = vector.create(self.pitch, self.yaw, 0)
end

return Look
```

Keep it as a file and give it to a node: `script_write(path="assets/scripts/look.luau", text=...)`, then `scene_add_node(name="<name>", components=[{"type": "TransformComponent"}, {"type": "ScriptComponent", "script": "assets/scripts/look.luau"}])`.

- No `dt`: the value is a distance, not a speed. Read it in `update`; `fixedUpdate` can run twice a frame and would turn twice.
- `input:captureCursor()` hides and locks the cursor, `input:releaseCursor()` gives it back. A pause only suspends the capture.
- On a phone these axes move by a finger dragged over a look area of a canvas (`UITouchLookComponent`; topic `content`, "Touch controls"), with the same script.
- Release before you show a menu: while captured, a click hits no element, and a modal canvas swallows it.
- In the editor a click on the Viewport captures and Escape releases; in a browser it takes a click. With no capture the mouse still turns (drag to look).

## A new key for the app
<!-- keywords: add a key, bind a key, new key, key binding, InputActions.xml -->

`doc_open(path="config/InputActions.xml")`, `doc_list_insert(document="config:InputActions", path="actions", value={"action": "Fire", "key": "F"})`, then `doc_save` before `play`: until then the game reads the file as it was (`play` names it in `unsaved`).

## Roll a ball
<!-- keywords: roll a ball, AddForce, AddImpulse, jump, push, velocity, physics script -->

`MoveX` rolls it, `Jump` jumps, in a 2D world (guide topic `content`, "Physics"). The ball: `TransformComponent`, `RectComponent` 40 by 40, `RigidBodyComponent`, `SphereColliderComponent`, something that draws it, this script. The floor: a `Static` body with a `BoxColliderComponent`.

```lua
local Ball = { push = 60, jump = 60, maxSpeed = 400 }

function Ball:start()
    self.body = self:component("RigidBodyComponent")
    self:on("ActionEvent", self.onAction)
end

function Ball:fixedUpdate(dt)
    local side = input:axis("MoveX")
    if side * self.body:GetLinearVelocity().x < self.maxSpeed then
        self.body:AddForce(vector.create(side * self.push, 0, 0))
    end
end

function Ball:onAction(event)
    -- on the ground the vertical speed is small (at the top of a jump too); y grows downwards, so up is negative
    if event.action == "Jump" and math.abs(self.body:GetLinearVelocity().y) < 50 then
        self.body:AddImpulse(vector.create(0, -self.jump, 0))
    end
end

return Ball
```

- `AddForce` lasts one step, so push in `fixedUpdate`; `AddImpulse` changes the velocity once, at the next step.
- An impulse is mass times velocity: this ball weighs about 0.13, so 60 lifts it off at about 480 units a second.
- `GetLinearVelocity()` is what the body has now, a push included after the next step; the field `linearVelocity` is what was written last.
- In 3D the same calls take `z` too, and y grows upwards.

## 3D rays, sweeps and overlaps from a script
<!-- keywords: raycast, shape cast, overlap, line of sight, PhysicsWorld3D, collision query -->

The physics world of a 3D scene says what is solid where, so a script needs no collision maths:

```lua
local world = self:sceneSystem("PhysicsWorld3D")
local hit = world:RayCast(from, to)            -- the nearest, or nil
local hits = world:RayCastAll(from, to)        -- all, nearest first
local first = world:ShapeCast({ kind = "Sphere", radius = 0.5 }, from, to)   -- a shape moved along it
local near = world:Overlap({ kind = "Box", size = vector.create(2, 2, 2) }, center)
```

- `from`, `to` and `center` are vectors in scene units.
- Shapes: `Sphere` (`radius`), `Box` (`size`, the full sides), `Capsule` (`radius`, `height` from end to end along Y). `rotation`, a `bagi.turn` table, turns a box or a capsule.
- The optional last argument filters: `{ layers = { "Wall" }, ignoreBody = self:node() }`. `layers` names the `collisionLayer` of what counts; `ignoreBody` is a node with a rigid body or a character controller to leave out, usually the caster's.
- A hit has `collider` (the component), `node` (its node), `bodyNode` (the body's), `point`, `normal` (towards the caster) and `distance` (how far the cast went; 0 for an overlap).
- A list starts at 1 and is empty when nothing is met. Sensors are never met.
- The world is as the last step left it: before the first step everything is `nil` or empty. The system is `nil` in a scene with no physics component.

## Third-person hero: the walk
<!-- keywords: third person, character controller, walk, jump, hero, CharacterControllerComponent -->

The controller stops at what is solid and climbs slopes and steps. Nodes (3D: topic `scene3d`):

- `World`: `PhysicsWorld3DComponent`.
- Floor and walls: `TransformComponent`, `RigidBodyComponent` (`bodyType` `Static`), `BoxColliderComponent` (`size`), `MeshRendererComponent`.
- `Hero`: `TransformComponent` (`y` 0.9 on a floor whose top is 0), `CharacterControllerComponent`, `CapsuleColliderComponent` (`radius` 0.3, `height` 1.8), this script, a `MeshRendererComponent` to draw it; no `RigidBodyComponent`. The node is the capsule's middle.

```lua
local Hero = { speed = 4, jump = 5 }

function Hero:start()
    self.body = self:component("CharacterControllerComponent")
    self:on("ActionEvent", self.onAction)
end

function Hero:update()
    -- MoveY is -1 for up: away from a camera that looks along -Z
    local move = vector.create(input:axis("MoveX"), 0, input:axis("MoveY"))
    if vector.magnitude(move) > 1 then move = vector.normalize(move) end
    self.body.moveVelocity = move * self.speed
end

function Hero:onAction(event)
    if event.action == "Jump" then
        self.body:Jump(self.jump)   -- does nothing in the air
    end
end

return Hero
```

- Walking is the field `moveVelocity`, units a second; its y is not used.
- `self.body:GetGroundState()` is `"OnGround"`, `"OnSteepGround"`, `"NotSupported"` or `"InAir"`. Also `GetGroundNode`, `GetGroundNormal`, `GetVelocity` (zero against a wall).

## Walk a character to a point
<!-- keywords: WalkTo, FindPath, GetWalkState, pathfinding, walk to a point, navigation, npc -->

`WalkTo(point)` of a `CharacterControllerComponent` walks it on foot around what is solid and static; its `moveVelocity` is ignored until the walk ends. Here the nodes `Hero` (a walker, "Third-person hero: the walk") and `Shop` (a `TransformComponent` alone) stand on a `Static` floor:

```lua
local GoToShop = {}

function GoToShop:start()
    self.hero = self:node("Hero")
    self.shop = self:node("Shop")
    self.body = self:find("Hero", "CharacterControllerComponent")
    self.world = self:sceneSystem("PhysicsWorld3D")
    self.asked = false
end

function GoToShop:update()
    if not self.asked and self.body:GetGroundState() == "OnGround" then
        self.asked = true
        local to = self.shop:worldPosition()
        self.points = #self.world:FindPath(self.hero:worldPosition(), to)
        self.walking = self.body:WalkTo(to)
    end
    self.state = self.body:GetWalkState()
end

return GoToShop
```

Give it to a node of its own: `script_write(path="assets/scripts/go_to_shop.luau", text=...)`, then `scene_add_node(name="GoToShop", components=[{"type": "ScriptComponent", "script": "assets/scripts/go_to_shop.luau"}])`.

- `WalkTo` answers false before the first step of the physics and when there is no path. `GetWalkState()` is `"Idle"`, `"Walking"`, `"Arrived"` or `"Stuck"`; `StopWalk()` ends a walk. A point with no path costs a full search at each try, so do not call it again every frame after `false`.
- `FindPath(from, to)` answers the points of a way at foot height, none when there is no way. It searches at each call: ask when you need it, not every frame.
- `WalkTo(point, { speed = 2, reach = 1 })`: units a second and how near ends the walk.

## Third-person hero: the camera
<!-- keywords: follow camera, third person camera, camera collision, stop at walls, spring arm -->

`Pivot` (`TransformComponent` with `rotation` "-15,0,0", this script) has a child `Camera` (`TransformComponent`, `Camera3DComponent`). The pivot follows `Hero`; the camera sits back along the pivot's Z, nearer when something solid is in the way.

```lua
local Follow = { height = 0.7, distance = 6, radius = 0.2 }

function Follow:start()
    self.place = self:component("TransformComponent")
    self.camera = self:find("Pivot/Camera", "TransformComponent")
    self.hero = self:node("Hero")
    self.world = self:sceneSystem("PhysicsWorld3D")
    self.shape = { kind = "Sphere", radius = self.radius }
    self.filter = { ignoreBody = self.hero }
end

function Follow:update()
    local from = self.hero:worldPosition() + vector.create(0, self.height, 0)
    self.place.x, self.place.y, self.place.z = from.x, from.y, from.z
    local far = self:node():worldPosition(vector.create(0, 0, self.distance))
    local hit = self.world:ShapeCast(self.shape, from, far, self.filter)
    self.camera.z = hit and hit.distance or self.distance
end

return Follow
```

- A sphere is swept, not a ray, so the view does not cut into a wall it grazes. Keep `radius` below the hero's, or the sweep can start inside a wall the hero touches.

## Sound, themes, Back
<!-- keywords: bagi.audio, bagi.theme, bagi.quality, graphics quality, BackEvent, back button, mute, sound volume -->

```lua
bagi.audio.setVolume("music", 0.5)     -- "master", "sfx", "music" or "ui": the slider position, 0 to 1
local level = bagi.audio.volume("music")
bagi.audio.setMuted("sfx", true)       -- the position stays; bagi.audio.muted("sfx") reads the mute
bagi.theme.set("dark")                 -- a theme of UIThemes.xml ("A dark theme with tokens")
local theme = bagi.theme.get()         -- "" in an app with no themes
bagi.quality.set("low")                -- the 3D picture: "low", "medium" or "high"; bagi.quality.get() reads it
```

- A level outside 0 to 1 is clamped. An unknown level, theme or quality is `not_found`.
- No call is kept between launches: put the person's choice into `bagi.store` and apply it in `start`. A sound level or a theme set while the editor plays stays after Stop, the quality is put back.
- `BackEvent` is the Back of a phone that nothing before the scripts took: not a focused text field, not a window that closed. Subscribe with `self:on("BackEvent", ...)` and call `bagi.takeBack()` when the screen has something to leave: a Back that nobody takes quits the app. The first call of one Back answers true, a call outside a Back false. The Escape key of a desktop does not send it, so give the screen a button too; `ui_back` presses it.
- An `AudioSourceComponent` of a node plays the clip of its field `clip`: `source:Play()`, `source:Stop()`, `source:IsPlaying()`.

## A dark theme with tokens
<!-- keywords: dark theme, light theme, UIThemes, color token, palette, night mode -->

A colour of the UI written as `@name` is a token: it takes the colour of the current theme, and `bagi.theme.set` recolours the open screen. The themes are the file `UIThemes.xml` in the `config` folder of the project. No tool here creates it: write it with your own file tool before the app starts, since it is read then, and with no such tool ask the person to.

```xml
<UIThemes default="light">
  <theme id="light">
    <color name="background" value="#eef1f5"/>
    <color name="panel" value="#ffffff"/>
    <color name="text" value="#1d2129"/>
    <color name="accent" value="#2f7dd1"/>
    <color name="track" value="#8a93a3"/>
  </theme>
  <theme id="dark">
    <color name="background" value="#14171c"/>
    <color name="panel" value="#2a303a"/>
    <color name="text" value="#eef1f5"/>
    <color name="accent" value="#5aa9ff"/>
    <color name="track" value="#4a5363"/>
  </theme>
  <contrast text="text" on="panel"/>
  <contrast text="text" on="background"/>
</UIThemes>
```

## A settings screen: the pages
<!-- keywords: settings screen, settings page, text field, name field, options menu -->

A `UIPages` on the canvas of the node `Screen`: `home` with a button, and `settings` with a name field, a greeting and a Done button. Its colours are tokens of "A dark theme with tokens". Add the entry with `scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value=...)`. Where that tool takes no `value`, put it into the `scene_snapshot(node="Screen")` canvas and give that to `scene_put`.

<!-- include: tools/control/guide/settings-screen.json -->

## A settings screen: the controls
<!-- keywords: settings screen, toggle, slider, sound switch -->

A sound toggle, a volume slider and a dark theme switch for the `settings` page. Add each entry as in "A settings screen: the pages", with `path="elements[0].children[1].children"`.

<!-- include: tools/control/guide/settings-controls.json -->

## A settings screen: the script
<!-- keywords: settings script, SetSound, SetVolume, SaveName, default values -->

Write it with `script_write(path="assets/scripts/settings.luau", text=...)`, add a `ScriptComponent` to the node `Screen` and set its `script` to that path. A toggle and a slider send the value the person asks for and keep none; the text field writes `name` itself, which lasts until Play stops. The sound, the volume and the theme are kept in `bagi.store`, and Back leaves the settings page.

<!-- include: tools/control/guide/settings-screen.luau -->

## A live chart: the element
<!-- keywords: chart, graph, plot, line chart, heat map, zoom, pan, value under the pointer -->

Two panels on the canvas of the node `Screen`: one draws two series of numbers as they grow, the other a heat map, a grid of values drawn as colours. Add each entry of the list with `scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value=...)`. Where that tool takes no `value`, add the entries to `elements` of the canvas in the snapshot of `scene_snapshot(node="Screen")` and give it to `scene_put`. `UIChartComponent` draws over the element's own box; `data` of an item of `series` is the name the script of the next recipe adds points to. An axis follows the data unless its end is written (`xMin`, `xMax`, `yMin`, `yMax`); `mode` of a series is `Line`, `Points` or `Both`. `axes` and `legend` false leave only the line.

- The value under the pointer (a finger held on the chart) is shown unless `readout` is false.
- `zoom` (`X`, `Y`, `Both`; without it none) lets the wheel zoom about the pointer and a drag pan along those axes. A zoom all the way out, or the cross in the plot, gives the axes back to the data.
- `heatmap` names a grid, drawn under the series on the same axes. `lowColor`, `highColor` are the ends of its colours, `valueMin`, `valueMax` the values they stand for; an end that is not written follows the cells.

<!-- include: tools/control/guide/chart.json -->

## A live chart: the script
<!-- keywords: chart script, graph script, plot live data, add a point, fill a heat map -->

Write it with `script_write(path="assets/scripts/chart.luau", text=...)`, add a `ScriptComponent` to the node `Screen` and set its `script` to that path. Then `play()`, `step()` and `ui_tree()`: an element has `chart` with its series, the ranges of the axes and the size and the value range of its heat map.

<!-- include: tools/control/guide/chart.luau -->

## A live chart: the data calls
<!-- keywords: bagi.charts, rolling window, clear a chart, grid of cells, chart errors -->

- `bagi.charts.add(name, x, y)` appends a point to the series `name`, which is made by its first point. The chart shows it at the next frame; a script keeps no handle of the chart, and several charts may show one series.
- `bagi.charts.limit(name, n)` keeps the newest `n` points, so the window rolls on.
- `bagi.charts.grid(name, columns, rows, x0, x1, y0, y1)` makes a grid that covers that part of the axes (without the four ends a unit per cell from 0); `bagi.charts.cell(name, column, row, value)` sets a cell, `column` and `row` from 1 with row 1 at the bottom. A cell never set is not drawn.
- `bagi.charts.clear(name)` drops the points of a series and unsets the cells of a grid of that name, `bagi.charts.clear()` drops all series with their limits and all grids. Stop drops them too.
- A value that is not a finite number is `bad_arguments`. A series or a grid too many, a window or a grid too large or a number too large to plot is `limit_exceeded`; a full series drops its oldest point with no error. A cell of a grid nobody made is `not_found`, a column or row outside it `out_of_range`.

## A worked mechanic
<!-- keywords: worked example, mechanic, write a luau script, clicker, score -->

The node slides to the right all the time, and each press of the button whose action is `"Jump"` lifts it by a step:

```lua
local Slider = { speed = 40, step = 16, jumps = 0 }

function Slider:start()
    self.place = self:component("TransformComponent")
    self:on("ActionEvent", self.onAction)
    print("slider: started at x", self.place.x)
end

function Slider:update(dt)
    self.place.x += self.speed * dt   -- per second, whatever the frame rate
end

function Slider:onAction(event)
    if event.action == "Jump" then
        self.jumps += 1
        self.place.y -= self.step
        print("slider: jump", self.jumps)
    end
end

function Slider:save()
    return { jumps = self.jumps }
end

function Slider:restore(state)
    self.jumps = state.jumps
end

return Slider
```

## Save a best score and settings
<!-- keywords: save, settings, best score, persist, bagi.store, player name, restart, launches -->

`bagi.store` keeps booleans, numbers and texts under names between launches. Read with a default, and write when something happens (a new best, a switch pressed), not every frame:

```lua
local Best = { points = 0 }

function Best:start()
    self.best = bagi.store.get("best", 0)
    self:on("ActionEvent", self.onAction)
end

function Best:onAction(event)
    if event.action == "Jump" then
        self.points += 1
        if self.points > self.best then
            self.best = self.points
            bagi.store.set("best", self.best)
        end
    end
end

return Best
```

- `bagi.store.set(name, nil)` removes one value, `bagi.store.clear()` all of them.
- The values are in the person's folder, one set per project (per program where there is none), never in the project's files. A program started with `--record` or `--replay` keeps them in memory only; a recording or a replay started in a running program (over the control API) uses the stored file, so it can start from other values than its record did.
- A Play you start (`play`, the editor command `play.play`) has values of its own, empty at first and kept between your runs: the person's are never read or changed. A program that your own tools launched keeps to them for its whole run, the Play run mode too.
- At most 256 values, a name of 64 bytes, a text of 1024 bytes: past a limit the error is `limit_exceeded`. A table is not a value: one name for each.
- To test a first start: `stop`, run the editor command `play.clearSaves` (App > Clear Saved Data; the tool `editor_command` where there is one), then `play`.
- To test the next start of the program: `scene_save`, run the editor command `file.restart` the same way, check `status`, then `play`. A `stop` and a `play` alone read the values from memory, not from the file.

## Values
<!-- keywords: values, numbers, vector, Vec2, Vec3d, double, Color, enum -->

- Numbers, booleans and texts are Luau's own; an enum is its name as a string.
- `Vec2`, `Vec3`, `IVec2` are a `vector` (`vector.create(x, y, z)`; `z` 0 for the two-component ones).
- `Vec4`, `Quat`, `Rect`, `Color` are a table with every field by name, such as `{ r = 255, g = 0, b = 0, a = 255 }`.
- A `Quat` field (a `rotation`) is also written in degrees. A 2D turn is `place.rotation = 45`, clockwise on the screen; a `vector` holds the angles x, y, z. Read, it is the table. `bagi.turn.of(numberOrVector)` and `bagi.turn.about(axis, degrees)` make such a table, `bagi.turn.mul(a, b)` turns `b`, then `a`.
- `Vec2d`, `Vec3d`, `Vec4d`, `Quatd` are such a table too, in double precision. A `vector` holds floats and is refused for them.
- A math value you read is a copy: assign the whole value back to change it.
- A colour of the UI (`color`, `textColor` and the others of an element or a component), read by its path, is `{ r, g, b, a }` in the current theme, plus `token = "accent"` when it names one. Write it a text, `"#RRGGBB"`, `"#RRGGBBAA"`, `"r,g,b,a"` or `"@accent"`, or such a table: with `token` it is the token, else the four channels.

## The roots, paths and lists
<!-- keywords: bagi.root, bagi.get, bagi.set, roots, paths, lists -->

```lua
local app = bagi.root("app")                     -- a root of the control API
local first = bagi.get(app, "items[1].name")     -- a path with indexes and keys
bagi.set(app, "slots[0]", 3)
```

The block shows the form only: the roots and their fields differ from app to app, and `script_guide` with no type lists the ones this app has. A list, a map or a pointer is not a value as a member: name an element with `bagi.get` / `bagi.set`, on a component too, as in `bagi.set(canvas, "elements[0].components[0].text", "Score 3")` for a text of a UI canvas. A field wins over a method of the same name. An unknown member is an error, not `nil`. An object that was removed is still a value, and each use of it is the error `stale_handle` (a removed node still answers `:exists()`, and `:remove()`, which does nothing).

## Methods with tables, lists and nodes
<!-- keywords: method arguments, struct, list result, out list, sceneSystem, scene system, component argument -->

```lua
local waves = self:sceneSystem("WaveSystem")        -- a system of the scene by its type name, nil while the scene has made none
local spawned = waves:Spawn({ count = 3, at = self:node("Gate") })
for _, enemy in spawned do enemy.visible = true end
```

The block shows the form only. `script_guide` with `type` gives a stub of each method a script can call, with the types it names; a method with no stub cannot be called.

- A struct is a table by field name: a field left out keeps its default, an unknown one refuses the call. A list is a table from 1. An enum is its name, a math value as in "Values" (a `Quat` is the table here, never degrees).
- A node is a node value, a component the object that `self:component` gives. A removed node or a component of another type is `bad_arguments`, and the method does not run.
- A struct or a list given back is a new table, so read it directly: `hits[1].node`. Where the C++ method fills a list of its caller (the hits of a ray), that list is its result.
- A node or component that is none, or of another scene, is `nil` in a result, and a list keeps no holes; a `NodeId` of another scene is a removed node instead. In a result table an integer beyond 2^53 is rounded and what is nested past 16 levels is left out.
- `rope:SetPin("End", { node = "Hook" }, 0.5)` moves an end (`Start` or `End`) of a `RopeComponent` to the node `Hook` over that many seconds, 0 being at once; the pin takes the fields of `start` and `end`. Pinning a free end, or freeing one with an empty `node`, lays the rope anew.
- `board:FindItemNode(7)` is the node an `ItemBoardComponent` shows for the item of that key, `nil` for a key it does not show.
- `board:SetMotionHeld(true)` holds the moves and the state transitions of an `ItemBoardComponent` where they are, as under a menu, and `false` lets them go on from there.

## Switch off, play a clip, burst particles
<!-- keywords: disable component, SetEnabled, play animation, clip finished, particles, burst -->

- `component:SetEnabled(false)` switches a component off and `true` on again, `component:IsEnabled()` reads it. One with nothing to switch off (a transform, a rect) goes on working.
- An `AnimatorComponent` or `SkeletonComponent` plays the clip its fields `clip`, `loop` and `speed` name: write them to start one. `animator:IsFinished("")` says that a clip without `loop` reached its end; `GetTime`, `SetTime(seconds, "")`, `Stop("")` and `SetLayerWeight(layer, weight)` take a layer by its name, `""` being the base.
- A particle emitter takes `emitter:Play()`, `Stop()`, `Clear()` and `IsEmitting()`. `emitter:BurstAtCenter(count, tint)` or `emitter:Burst(x, y, count, tint)` of a `ParticleEmitterComponent`, and `Burst(count, tint)` of a `ParticleEmitter3DComponent`, spawn at once: a count below 0 is the effect's `burstCount`, `tint` is `{ r = 255, g = 255, b = 255, a = 255 }`.

## Reading and setting the state
<!-- keywords: script state, test a script, set a variable, rare state, script_state -->

Keep what a node remembers in fields of `self`: `script_state(node="Board")` shows them while the app plays, and `script_state(node="Board", member="score", value=99)` sets one, so a rare case (the last level, a full board) is tested by setting it instead of playing up to it. Of several scripts on a node, `index` or `script` (the file) names one. A `local` of the chunk is one value for every instance and no tool reaches it.

## Errors
<!-- keywords: script error, path:line, code, message, script log -->

- A text that does not compile reads `path:line: message`.
- An error while running is one error line with path and line, is kept in the component's `error`, and stops that instance: no more calls until `script` is written, the file changes or the component is attached anew. Other scripts go on.
- An engine refusal inside it reads `path:line: code: message`; `pcall` catches it.
- `print` writes to the log, which `script_log` gives back; `warn` writes a warning there. `warn` what is odd, `assert` what the script cannot do without.
- The call that moves the game next (`step`, a click, a key) answers with `scriptErrors` and `scriptWarnings`: topic `tools`, "step".

## Limits
<!-- keywords: limits, script limit, memory, too long, read-only, _G -->

- A script reaches no file, network or process; what must outlive the program goes into `bagi.store`. The builtins, their tables and `_G` are read-only: `_G.x = v` is an error, a plain `x = v` or a field of `self` is the way to keep a value.
- A call that runs too long, and scripts that hold too much memory, end in the error `path:line: script limit: ...`, which `pcall` does not stop. It stops the instance as any error does; after a memory error its `self` is dropped too. Never wait in a loop: do a little each `update`.
- The scripts of one frame share a budget. Once it is spent, the other `update`s and handlers of that frame are not called, and their events are lost.
- Refused: a search (`string.find`, `match`, `gsub`, `split`, ...) of a long pattern in a long text, `table.sort` of long strings without a comparator, a library function given to `table.sort`.
- `print` and `warn` write a limited number of lines a frame and cut a long one.
- An instance holds a limited number of subscriptions, `self:on` and `self:listen` together, and the scripts may write a limited amount of new text into name fields (`PoolString`): past either the error is `limit_exceeded`.
