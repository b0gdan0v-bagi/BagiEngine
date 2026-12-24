local Population = { rabbits = 40, foxes = 10, day = 0 }

local DAYS_PER_SECOND = 4
local KEPT_POINTS = 600
-- the heat map counts the steps the model spent in each square of the plane of rabbits and foxes
local COLUMNS, ROWS = 24, 14
local RABBITS_PER_COLUMN, FOXES_PER_ROW = 5, 4

function Population:start()
    for _, name in { "rabbits", "foxes" } do
        bagi.charts.clear(name)
        bagi.charts.limit(name, KEPT_POINTS)
    end
    self.visits = {}
    bagi.charts.clear("visits")
    bagi.charts.grid("visits", COLUMNS, ROWS, 0, COLUMNS * RABBITS_PER_COLUMN, 0, ROWS * FOXES_PER_ROW)
end

function Population:fixedUpdate(dt)
    local days = dt * DAYS_PER_SECOND
    -- the foxes count the rabbits of this step, not of the last one, so the two waves neither die out nor grow
    self.rabbits += (0.5 - 0.02 * self.foxes) * self.rabbits * days
    self.foxes += (0.008 * self.rabbits - 0.4) * self.foxes * days
    self.day += days
    bagi.charts.add("rabbits", self.day, self.rabbits)
    bagi.charts.add("foxes", self.day, self.foxes)
    self:countVisit()
end

function Population:countVisit()
    -- columns and rows count from 1
    local column = math.min(math.floor(self.rabbits / RABBITS_PER_COLUMN) + 1, COLUMNS)
    local row = math.min(math.floor(self.foxes / FOXES_PER_ROW) + 1, ROWS)
    local index = (row - 1) * COLUMNS + column
    self.visits[index] = (self.visits[index] or 0) + 1
    bagi.charts.cell("visits", column, row, self.visits[index])
end

return Population
