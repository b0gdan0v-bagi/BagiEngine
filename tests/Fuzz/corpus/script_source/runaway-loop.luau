local Runaway = {}

function Runaway:start()
    while true do
        pcall(function() while true do end end)
    end
end

function Runaway:update(dt)
    local function down() return down() end
    down()
end

return Runaway
