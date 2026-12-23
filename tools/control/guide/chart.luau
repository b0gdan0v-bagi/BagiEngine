local Population = { rabbits = 40, foxes = 10, day = 0 }

local DAYS_PER_SECOND = 4
local KEPT_POINTS = 600

function Population:start()
    for _, name in { "rabbits", "foxes" } do
        bagi.charts.clear(name)
        bagi.charts.limit(name, KEPT_POINTS)
    end
end

function Population:fixedUpdate(dt)
    local days = dt * DAYS_PER_SECOND
    -- the foxes count the rabbits of this step, not of the last one, so the two waves neither die out nor grow
    self.rabbits += (0.5 - 0.02 * self.foxes) * self.rabbits * days
    self.foxes += (0.008 * self.rabbits - 0.4) * self.foxes * days
    self.day += days
    bagi.charts.add("rabbits", self.day, self.rabbits)
    bagi.charts.add("foxes", self.day, self.foxes)
end

return Population
