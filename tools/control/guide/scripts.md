# Scripts of this engine (Luau)

A script is a `.luau` file under `assets/` that returns a table, the class:

```lua
local Spin = { speed = 90 }   -- the class: defaults
function Spin:start() end
function Spin:update(dt) end
return Spin
```

The component `ScriptComponent` runs it on its node: its field `script` is the file's path, its field `error` (read only) the last error. A node holds one `ScriptComponent`, so one script per node: put everything that node does into it. Each component has its own instance, a table that reads the class: a write to `self` stays in the instance.

## When the engine calls what
<!-- keywords: luau, script hooks, start, update, stop, save, restore -->

All are optional.

- `start()`: at the first update of a playing scene. Nothing runs when a script is attached, so editing runs no script.
- `fixedUpdate(dt)`, then `update(dt)`: every frame after that, `dt` in seconds. Not while the component is disabled or its scene inactive. Which of the two the class has is asked once, after `start`.
- `stop()`: when a started instance leaves (the component is detached, `script` is written). It must not add, remove or move nodes: `spawn`, `clone` and `remove` are refused in it (`not_callable`). Quitting calls no `stop`.
- `save()` and `restore(state)`: keep state when the file is changed while it runs. The old instance's `save` gives a table, the new one gets it in `restore` after its `start`. Without both, or when `save` gives `nil`, the new code just starts. They serve a reload only: what must outlive the program goes into `bagi.store` (recipe "Save a best score and settings").

## Its own node and others
<!-- keywords: script node, self, self:find, other node, component field -->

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
- A node has `:component(type)`, `:node(path)`, `:exists()`, `:remove()`, and `name` (read only), `layer`, `visible`. It is there at once, its script starts at its first update, it is never saved.
- After `remove` scripts see it gone at once; it leaves before the next physics step or frame. `stop` can neither spawn, clone nor remove.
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

`self:on(name, handler)` calls `handler(self, event)` on each global event of that name; `self:on(object, member, handler)` on an event member of an object. `event` is a new table of the event's fields. Subscribe in `start`. A handler is called while the component is enabled and its scene active; an event that comes otherwise is lost.

A button sends `ActionEvent`, and `event.action` is the action name the button was given (read it from the button's canvas with `scene_get`; do not guess it).

A key or a gamepad button that the app maps to an action sends the same event (recipe "Keyboard input"). A script hears no raw key and no swipe.

## UI variables
<!-- keywords: bagi.vars, variables, text field, toggle, slider, bind -->

A text on the screen shows `{name}` and a control holds `bind="name"`: both read a UI variable, which a script reads and writes.

```lua
local name = bagi.vars.get("name", "")     -- the default when nobody set it, else nil
bagi.vars.set("volume", 7.5)               -- a text, a number or a boolean; nil removes
```

A value is a text: `get` gives `"true"` or `"7.5"`, so compare with a text or use `tonumber`. A text field writes its variable itself; a toggle and a slider only show it, so answer their `ActionEvent` with `bagi.vars.set(..., event.value)`. A variable lasts until Play stops.

## Keyboard input
<!-- keywords: keyboard, key, gamepad, stick, input:down, input:axis, InputActions, move with arrows -->

`config/InputActions.xml` of the app maps keys, mouse buttons and gamepads to **actions** (down or up) and **axes** (-1 to 1). Scripts know only the names, so a key, a gamepad and a button on the screen are one thing to them.

- A press: `ActionEvent` with `event.action`, once when the action goes down. There is no release event.
- A held action: `input:down("Jump")`, true while something holds it (a button on the screen only sends the press).
- An axis: `input:axis("MoveX")`, in `update`. `y` grows downwards, as on the screen.
- A name the map does not have is the error `not_found`; `script_guide()` lists the names of this app.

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

An app with no file of its own has the engine's: `MoveX` and `MoveY` (arrows, A/D and W/S, the d-pad, the left stick) and `Jump` (Space, gamepad `a`). The app's file replaces it whole:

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

A row has one source: `key` (SDL scancode name, a place on the keyboard), `mouse` (`left`, `right`, `middle`), `button` (SDL gamepad button name) or `gamepadAxis` (for an action with a `threshold`, whose sign is the direction). A click that a button on the screen takes fires no `mouse` binding. A bad row is skipped with an error in the log.

## A settings screen: the controls
<!-- keywords: settings screen, toggle, slider, text field, name field, options menu -->

A name field, a sound toggle, a volume slider and a greeting, as elements of the canvas on the node `Screen`. Add each entry of the list with `scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value=...)`. Where that tool takes no `value`, add the entries to `elements` of the canvas in the snapshot of `scene_snapshot(node="Screen")` and give it to `scene_put`. The script of the next recipe stores what the toggle and the slider ask for.

<!-- include: tools/control/guide/settings-screen.json -->

## A settings screen: the script
<!-- keywords: settings script, SetSound, SetVolume, SaveName, default values -->

Write it with `script_write(path="assets/scripts/settings.luau", text=...)`, add a `ScriptComponent` to the node `Screen` and set its `script` to that path. A toggle and a slider send the value the person asks for and keep none; the text field writes `name` itself. The values last until Play stops.

<!-- include: tools/control/guide/settings-screen.luau -->

## A live chart: the element
<!-- keywords: chart, graph, plot, line chart, heat map, zoom, pan, value under the pointer -->

Two panels on the canvas of the node `Screen`: one draws two series of numbers as they grow, the other a heat map, a grid of values drawn as colours. Add each entry of the list with `scene_list_insert(node="Screen", component="UICanvasComponent", path="elements", value=...)`. Where that tool takes no `value`, add the entries to `elements` of the canvas in the snapshot of `scene_snapshot(node="Screen")` and give it to `scene_put`. `UIChartComponent` draws over the element's own box; `data` of an item of `series` is the name the script of the next recipe adds points to. An axis follows the data unless its end is written (`xMin`, `xMax`, `yMin`, `yMax`); `mode` of a series is `Line`, `Points` or `Both`.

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
- The values are in the person's folder, one set per project (per program where there is none), never in the project's files. A recorded or replayed session keeps them in memory only.
- At most 256 values, a name of 64 bytes, a text of 1024 bytes: past a limit the error is `limit_exceeded`. A table is not a value: one name for each.
- To test a first start: `stop`, run the editor command `play.clearSaves` (App > Clear Saved Data; the tool `editor_command` where there is one), then `play`.

## Values
<!-- keywords: values, numbers, vector, Vec2, Vec3d, double, Color, enum -->

- Numbers, booleans and texts are Luau's own; an enum is its name as a string.
- `Vec2`, `Vec3`, `IVec2` are a `vector` (`vector.create(x, y, z)`; `z` 0 for the two-component ones).
- `Vec4`, `Quat`, `Rect`, `Color` are a table with every field by name, such as `{ r = 255, g = 0, b = 0, a = 255 }`.
- `Vec2d`, `Vec3d`, `Vec4d`, `Quatd` are such a table too, in double precision. A `vector` holds floats and is refused for them.
- A math value you read is a copy: assign the whole value back to change it.

## The roots, paths and lists
<!-- keywords: bagi.root, bagi.get, bagi.set, roots, paths, lists -->

```lua
local app = bagi.root("app")                     -- a root of the control API
local first = bagi.get(app, "items[1].name")     -- a path with indexes and keys
bagi.set(app, "slots[0]", 3)
```

The block shows the form only: the roots and their fields differ from app to app, and `script_guide` with no type lists the ones this app has. A list, a map or a pointer is not a value as a member: name an element with `bagi.get` / `bagi.set`, on a component too, as in `bagi.set(canvas, "elements[0].components[0].text", "Score 3")` for a text of a UI canvas. A field wins over a method of the same name. An unknown member is an error, not `nil`. An object that was removed is still a value, and each use of it is the error `stale_handle` (a removed node still answers `:exists()`).

## Errors
<!-- keywords: script error, path:line, code, message, script log -->

- A text that does not compile reads `path:line: message`.
- An error while running is one error line with path and line, is kept in the component's `error`, and stops that instance: no more calls until `script` is written, the file changes or the component is attached anew. Other scripts go on.
- An engine refusal inside it reads `path:line: code: message`; `pcall` catches it.
- `print` writes to the log, which `script_log` gives back.

## Limits
<!-- keywords: limits, script limit, memory, too long, read-only, _G -->

- A script reaches no file, network or process; what must outlive the program goes into `bagi.store`. The builtins, their tables and `_G` are read-only: `_G.x = v` is an error, a plain `x = v` or a field of `self` is the way to keep a value.
- A call that runs too long, and scripts that hold too much memory, end in the error `path:line: script limit: ...`, which `pcall` does not stop. It stops the instance as any error does; after a memory error its `self` is dropped too. Never wait in a loop: do a little each `update`.
- The scripts of one frame share a budget. Once it is spent, the other `update`s and handlers of that frame are not called, and their events are lost.
- Refused: a search (`string.find`, `match`, `gsub`, `split`, ...) of a long pattern in a long text, `table.sort` of long strings without a comparator, a library function given to `table.sort`.
- `print` writes a limited number of lines a frame and cuts a long one.
- An instance holds a limited number of `self:on` subscriptions, and the scripts may write a limited amount of new text into name fields (`PoolString`): past either the error is `limit_exceeded`.
