-- Echo Bells: the bells light up in turn and the player rings them in the same order; each round is one bell longer.
-- Echoing the whole tune wins, a wrong bell ends the game. The tune is a fixed table, so every game is the same.
local Bells = {
    tune = { 1, 3, 2, 4, 2, 1 }, -- a round plays its first bells, one more each time
    bells = 4, -- the elements Bell1.. of the screen
    lead = 0.8, -- seconds of silence before a round is played
    beat = 0.8, -- seconds from one bell to the next
    ring = 0.55, -- seconds a played bell stays lit
    flash = 0.25, -- seconds a pressed bell stays lit
}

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

function Bells:start()
    self.canvas = self:component("UICanvasComponent")
    self.paths = elementPaths(self.canvas)
    self.phase = "idle" -- then "playing" and "echo" round by round, and "over"
    for bell = 1, self.bells do
        self:show(bell, false)
    end
    self:on("ActionEvent", self.onAction)
end

function Bells:show(bell, lit)
    bagi.set(self.canvas, self.paths["Bell" .. bell] .. ".children[0].style.visible", lit)
end

-- Lights one bell and no other; nil: none
function Bells:light(bell)
    if bell == self.lit then
        return
    end
    if self.lit then
        self:show(self.lit, false)
    end
    if bell then
        self:show(bell, true)
    end
    self.lit = bell
end

function Bells:say(text)
    bagi.set(self.canvas, self.paths.Status .. ".components[0].text", text)
end

function Bells:play(length)
    self.phase = "playing"
    self.length = length
    self.clock = -self.lead
    self:say("Listen: " .. length .. " of " .. #self.tune)
end

function Bells:fixedUpdate(dt)
    if self.flashing then
        self.flashing -= dt
        if self.flashing <= 0 then
            self.flashing = nil
            self:light(nil)
        end
    end
    if self.phase ~= "playing" then
        return
    end
    self.clock += dt
    if self.clock < 0 then
        return
    end
    local note = math.floor(self.clock / self.beat) + 1
    if note > self.length then
        self:light(nil)
        self.phase = "echo"
        self.at = 1
        self:say("Your turn")
        return
    end
    local ringing = self.clock - (note - 1) * self.beat < self.ring
    self:light(if ringing then self.tune[note] else nil)
end

function Bells:onAction(event)
    if event.action == "BellStart" then
        self.flashing = nil
        self:light(nil)
        self:play(1)
    elseif event.action == "BellRing" and self.phase == "echo" then
        self:answer(tonumber(event.value))
    end
end

function Bells:answer(bell)
    self:light(bell)
    self.flashing = self.flash
    if bell ~= self.tune[self.at] then
        self.phase = "over"
        self:say("Wrong bell. Press Start to try again.")
    elseif self.at < self.length then
        self.at += 1
    elseif self.length < #self.tune then
        self:play(self.length + 1)
    else
        self.phase = "over"
        self:say("You echoed all " .. #self.tune .. " bells. You win!")
    end
end

return Bells
