-- Rain Barrel: drops fall in lanes, Left and Right move the barrel from lane to lane. A full barrel wins, too many drops past it lose.
-- The lanes of the drops are a fixed table, so every round is the same rain.
local Rain = {
    lanes = { 240, 440, 640, 840, 1040 }, -- the middle of each lane
    rain = { 3, 4, 2, 3, 5, 4, 2, 1, 3, 4, 2, 3 }, -- the lane of each drop in turn
    goal = 10, -- drops that fill the barrel
    lives = 3, -- drops that may get past, the last one included
    interval = 1.25, -- seconds from one drop to the next
    speed = 200, -- units a second
    top = 100, -- where a drop appears
    drops = 4, -- the nodes Drop1.. of the scene: as many as are in the air at once
}

local BARREL_PARTS = { "Barrel", "BandTop", "BandBottom", "Water" }

-- The path of each element of the canvas by its name, so an element moved in the list is still found
local function elementPaths(canvas)
    local paths = {}
    local index = 0
    while true do
        local path = "elements[" .. index .. "]"
        local ok, name = pcall(bagi.get, canvas, path .. ".name")
        if not ok then
            return paths
        end
        paths[name] = path
        index += 1
    end
end

function Rain:part(name)
    return {
        place = self:find(name, "TransformComponent"),
        half = self:find(name, "RectComponent").width / 2,
        look = self:find(name, "QuadRendererComponent"),
    }
end

function Rain:start()
    self.canvas = self:component("UICanvasComponent")
    self.paths = elementPaths(self.canvas)
    self.barrel = {}
    for _, name in BARREL_PARTS do
        table.insert(self.barrel, self:part(name))
    end
    self.pool = {}
    for i = 1, self.drops do
        table.insert(self.pool, self:part("Drop" .. i))
    end
    -- The height at which a drop's lower edge reaches the barrel
    self.rim = self.barrel[1].place.y - self:find("Drop1", "RectComponent").height
    self:on("ActionEvent", self.onAction)
    self:reset()
end

function Rain:reset()
    self.lane = 3
    self.caught = 0
    self.missed = 0
    self.fallen = 0
    self.wait = 1
    self.over = false
    for _, drop in self.pool do
        self:hide(drop)
    end
    self:carry()
    self:count()
    self:say("")
end

function Rain:fixedUpdate(dt)
    if self.over then
        return
    end
    self.wait -= dt
    if self.wait <= 0 then
        self.wait += self.interval
        self:release()
    end
    for _, drop in self.pool do
        if drop.lane then
            drop.place.y += self.speed * dt
            if drop.place.y >= self.rim then
                self:land(drop)
            end
        end
    end
end

function Rain:release()
    for _, drop in self.pool do
        if not drop.lane then
            drop.lane = self.rain[self.fallen % #self.rain + 1]
            self.fallen += 1
            drop.place.x = self.lanes[drop.lane] - drop.half
            drop.place.y = self.top
            self:shade(drop, 255)
            return
        end
    end
end

function Rain:land(drop)
    if drop.lane == self.lane then
        self.caught += 1
    else
        self.missed += 1
    end
    self:hide(drop)
    self:count()
    if self.caught >= self.goal then
        self:finish("The barrel is full. You win!")
    elseif self.missed >= self.lives then
        self:finish("The rain got away. Try again!")
    end
end

function Rain:finish(text)
    self.over = true
    for _, drop in self.pool do
        self:hide(drop)
    end
    self:say(text)
end

function Rain:shade(drop, alpha)
    local color = drop.look.color
    color.a = alpha
    drop.look.color = color
end

function Rain:hide(drop)
    drop.lane = nil
    self:shade(drop, 0)
end

-- Every part of the barrel stands in the middle of its lane
function Rain:carry()
    for _, part in self.barrel do
        part.place.x = self.lanes[self.lane] - part.half
    end
end

function Rain:count()
    self:write("Caught", "Caught " .. self.caught .. " / " .. self.goal)
    self:write("Missed", "Missed " .. self.missed .. " / " .. self.lives)
end

function Rain:say(text)
    self:write("Status", text)
end

function Rain:write(element, text)
    bagi.set(self.canvas, self.paths[element] .. ".components[0].text", text)
end

function Rain:onAction(event)
    if event.action == "BarrelRestart" then
        self:reset()
    elseif not self.over and (event.action == "BarrelLeft" or event.action == "BarrelRight") then
        local step = if event.action == "BarrelLeft" then -1 else 1
        self.lane = math.clamp(self.lane + step, 1, #self.lanes)
        self:carry()
    end
end

return Rain
