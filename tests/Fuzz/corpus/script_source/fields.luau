local base = 4
local Patrol = {
    fields = {
        speed = 80,
        greeting = "halt",
        loop = true,
        offset = vector.create(0, -16, 0),
        tint = { type = "color", default = "#ff8800" },
        range = { type = "number", default = 100, min = 0, max = 500, tooltip = "pixels" },
        push = { type = "vector", default = vector.create(1, 2) },
        computed = base * 2,
        ["two words"] = 1e999,
        update = -(-1),
        { type = "number", mim = 0 },
    },
}
function Patrol:update(dt)
    self.speed = self.speed + dt
end
return (Patrol :: any)
