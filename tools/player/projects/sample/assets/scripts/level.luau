-- The rule of the sample's level: a press of Score lifts the flag a step, and the press that reaches the goal ends the round
local Level = { step = 60, goal = 3 }

function Level:start()
    self.place = self:component("TransformComponent")
    self.home = self.place.y
    self.score = 0
    self:on("ActionEvent", self.onAction)
    print("level.luau: started")
end

function Level:onAction(event)
    if event.action ~= "SampleScore" then
        return
    end
    self.score += 1
    local won = self.score >= self.goal
    if won then
        self.score = 0
    end
    self:settle()
    if won then
        bagi.root("game"):ShowSceneNamed("Menu")
    end
end

-- The place follows from what is saved, so changed code shows without another press
function Level:settle()
    self.place.y = self.home - self.step * self.score
end

function Level:save()
    return { home = self.home, score = self.score }
end

function Level:restore(state)
    self.home = state.home
    self.score = state.score
    self:settle()
end

return Level
