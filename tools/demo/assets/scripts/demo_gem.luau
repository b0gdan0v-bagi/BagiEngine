-- The gem hops a step up on each Burst and comes home after the third (tools/demo/CLAUDE.md, "The components")
local Gem = { rise = 24, hops = 0 }

function Gem:start()
    self.place = self:component("TransformComponent")
    self.home = self.place.y
    self:on("ActionEvent", self.onAction)
    print("demo_gem.luau: started")
end

function Gem:onAction(event)
    if event.action == "DemoBurst" then
        self.hops += 1
        self:settle()
    end
end

-- The place follows from what is saved, so changed code shows without another Burst
function Gem:settle()
    self.place.y = self.home - self.rise * (self.hops % 4)
end

function Gem:save()
    return { home = self.home, hops = self.hops }
end

function Gem:restore(state)
    self.home = state.home
    self.hops = state.hops
    self:settle()
end

return Gem
