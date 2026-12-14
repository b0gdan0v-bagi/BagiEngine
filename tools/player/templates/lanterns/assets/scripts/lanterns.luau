-- Lantern Row: a button toggles the lantern above it and the neighbours of that lantern; all five lit wins.
-- A start pattern has to be one the buttons can turn into all lit: with five in a row only half of them are.
local Lanterns = { start_lit = { false, true, false, false, true } }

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

function Lanterns:start()
    self.canvas = self:component("UICanvasComponent")
    self.paths = elementPaths(self.canvas)
    self:on("ActionEvent", self.onAction)
    self:reset()
end

function Lanterns:reset()
    self.lit = table.clone(self.start_lit)
    self.moves = 0
    self.won = false
    for i = 1, #self.lit do
        self:show(i)
    end
    self:say("Light all five lanterns")
end

function Lanterns:show(i)
    bagi.set(self.canvas, self.paths["Lantern" .. i] .. ".children[0].style.visible", self.lit[i])
end

function Lanterns:say(text)
    bagi.set(self.canvas, self.paths.Status .. ".components[0].text", text)
end

function Lanterns:onAction(event)
    if event.action == "LanternRestart" then
        self:reset()
    elseif event.action == "LanternPress" and not self.won then
        self:press(tonumber(event.value))
    end
end

function Lanterns:press(pressed)
    for i = math.max(pressed - 1, 1), math.min(pressed + 1, #self.lit) do
        self.lit[i] = not self.lit[i]
        self:show(i)
    end
    self.moves += 1
    self.won = not table.find(self.lit, false)
    if self.won then
        self:say("All five are lit, in " .. self.moves .. " moves!")
    else
        self:say("Moves: " .. self.moves)
    end
end

return Lanterns
