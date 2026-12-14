-- Snake: the four buttons steer it, it eats the red square and grows, a wall or its own body ends the round
local Snake = {
    columns = 14,
    rows = 10,
    cell = 56,
    origin = vector.create(40, 110, 0), -- the top left corner of the board
    interval = 0.3, -- seconds from one move to the next
    parts = 24, -- the nodes Game/Part1.. of the scene: the longest snake there is
}

local TURNS = {
    SnakeUp = vector.create(0, -1, 0),
    SnakeDown = vector.create(0, 1, 0),
    SnakeLeft = vector.create(-1, 0, 0),
    SnakeRight = vector.create(1, 0, 0),
}

function Snake:start()
    self.canvas = self:component("UICanvasComponent")
    self.pool = {}
    for i = 1, self.parts do
        local name = "Game/Part" .. i
        self.pool[i] = { place = self:find(name, "TransformComponent"), look = self:find(name, "QuadRendererComponent") }
    end
    self.food = self:find("Game/Food", "TransformComponent")
    self:on("ActionEvent", self.onAction)
    self:reset()
end

function Snake:reset()
    self.body = { vector.create(3, 5, 0), vector.create(2, 5, 0), vector.create(1, 5, 0) } -- the head first
    self.heading = TURNS.SnakeRight
    self.turn = self.heading
    self.score = 0
    self.wait = self.interval
    self.over = false
    self:feed()
    self:draw()
    self:say("Eat the red squares")
end

function Snake:covers(cell, length)
    for i = 1, length do
        if self.body[i] == cell then
            return true
        end
    end
    return false
end

-- The next free cell from a place that depends on the score alone, so every round is the same
function Snake:feed()
    local cells = self.columns * self.rows
    local first = (self.score * 47 + 76) % cells
    for offset = 0, cells - 1 do
        local index = (first + offset) % cells
        local cell = vector.create(index % self.columns, index // self.columns, 0)
        if not self:covers(cell, #self.body) then
            self.meal = cell
            return
        end
    end
end

-- A node's x and y are the top left corner of its square, so a smaller square is set in by a margin
function Snake:put(place, cell, size)
    local margin = (self.cell - size) / 2
    place.x = self.origin.x + cell.x * self.cell + margin
    place.y = self.origin.y + cell.y * self.cell + margin
end

function Snake:draw()
    for i, part in self.pool do
        local cell = self.body[i]
        local color = part.look.color
        color.a = if cell then 255 else 0
        part.look.color = color
        if cell then
            self:put(part.place, cell, self.cell - 6)
        end
    end
    self:put(self.food, self.meal, 40)
    bagi.set(self.canvas, "elements[0].components[0].text", "Score " .. self.score)
end

function Snake:say(text)
    bagi.set(self.canvas, "elements[1].components[0].text", text)
end

function Snake:fixedUpdate(dt)
    if self.over then
        return
    end
    self.wait -= dt
    if self.wait <= 0 then
        self.wait += self.interval
        self:advance()
    end
end

function Snake:advance()
    self.heading = self.turn
    local head = self.body[1] + self.heading
    local eats = head == self.meal
    -- The end of the tail moves away in this same step, unless the snake grows
    local length = if eats then #self.body else #self.body - 1
    if head.x < 0 or head.x >= self.columns or head.y < 0 or head.y >= self.rows or self:covers(head, length) then
        self:finish("Game over. Press Restart")
        return
    end
    table.insert(self.body, 1, head)
    if eats then
        self.score += 1
        if #self.body >= self.parts then
            self:draw()
            self:finish("You win! Press Restart")
            return
        end
        self:feed()
    else
        table.remove(self.body)
    end
    self:draw()
end

function Snake:finish(text)
    self.over = true
    self:say(text)
end

function Snake:onAction(event)
    local turn = TURNS[event.action]
    if event.action == "SnakeRestart" then
        self:reset()
    elseif turn and turn + self.heading ~= vector.zero then -- a snake cannot turn back into itself
        self.turn = turn
    end
end

return Snake
