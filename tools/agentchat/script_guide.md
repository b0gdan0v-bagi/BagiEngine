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

All are optional.

- `start()`: at the first update of a playing scene. Nothing runs when a script is attached, so editing runs no script.
- `fixedUpdate(dt)`, then `update(dt)`: every frame after that, `dt` in seconds. Not while the component is disabled or its scene inactive. Which of the two the class has is asked once, after `start`.
- `stop()`: when a started instance leaves (the component is detached, `script` is written). It must not add, remove or move nodes. Quitting calls no `stop`.
- `save()` and `restore(state)`: keep state when the file is changed while it runs. The old instance's `save` gives a table, the new one gets it in `restore` after its `start`. Without both, or when `save` gives `nil`, the new code just starts.

## Its own node and others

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

A component is an object: read and write its fields, call its methods with `:`. Keep it in `self` in `start` rather than asking every frame.

## Events

`self:on(name, handler)` calls `handler(self, event)` on each global event of that name; `self:on(object, member, handler)` on an event member of an object. `event` is a new table of the event's fields. Subscribe in `start`. A handler is called while the component is enabled and its scene active; an event that comes otherwise is lost.

A button sends `ActionEvent`, and `event.action` is the action name the button was given (read it from the button's canvas with `scene_get`; do not guess it).

## A worked mechanic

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

## Values

- Numbers, booleans and texts are Luau's own; an enum is its name as a string.
- `Vec2`, `Vec3`, `IVec2` are a `vector` (`vector.create(x, y, z)`; `z` 0 for the two-component ones).
- `Vec4`, `Quat`, `Rect`, `Color` are a table with every field by name, such as `{ r = 255, g = 0, b = 0, a = 255 }`.
- A math value you read is a copy: assign the whole value back to change it.

## The roots, paths and lists

```lua
local game = bagi.root("game")                    -- a root of the control API
local first = bagi.get(game, "items[1].name")     -- a path with indexes and keys
bagi.set(game, "slots[0]", 3)
```

The block shows the form only: the roots and their fields are those of the index below. A list, a map or a pointer is not a value as a member: name an element with `bagi.get` / `bagi.set`. A field wins over a method of the same name. An unknown member is an error, not `nil`. An object that was removed is still a value, and each use of it is the error `stale_handle`.

## Errors

- A text that does not compile reads `path:line: message`.
- An error while running is one error line with path and line, is kept in the component's `error`, and stops that instance: no more calls until `script` is written, the file changes or the component is attached anew. Other scripts go on.
- An engine refusal inside it reads `path:line: code: message`; `pcall` catches it.
- `print` writes to the log, which `script_log` gives back.

**There is no sandbox and no limit on time or memory.** A loop that does not end hangs the editor, with the person's unsaved work in it: never wait in a loop, do a little each `update` instead.
