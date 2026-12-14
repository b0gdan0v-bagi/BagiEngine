local Hog = { held = {} }

function Hog:start()
    for i = 1, 100 do
        self.held[i] = string.rep("x", 100000 * i)
    end
end

function Hog:update(dt)
    table.create(1000000, 0)
    buffer.create(100000000)
end

function Hog:save()
    local held = {}
    while true do
        held[#held + 1] = { held }
    end
end

return Hog
