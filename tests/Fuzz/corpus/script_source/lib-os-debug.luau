print(os.clock() >= 0, os.time({ year = 2000, month = 1, day = 1 }), os.date("!%Y-%m-%d", 0), os.difftime(1, 0))
local function who()
    return debug.info(1, "slnaf")
end
print(who())
print(debug.traceback("here", 1))
setfenv(1, setmetatable({}, { __index = getfenv(1) }))
later = 1
return {}
