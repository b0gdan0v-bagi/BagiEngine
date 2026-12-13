local meta = { __index = function(_, key) return key end, __tostring = function() return "made" end, __add = function(a, b) return a end }
local value = setmetatable({}, meta)
assert(value.name == "name" and tostring(value + 1) == "made")
for i, item in ipairs({ 1, 2, 3 }) do
    rawset(value, i, item)
end
print(select("#", unpack({ 1, 2 })), next(value), rawlen(value), typeof(value), type(newproxy(true)), tonumber("0x10"), gcinfo())
print(pcall(error, { code = 1 }), xpcall(error, function(message) return message end, "no"), getfenv(1) ~= nil, _VERSION)
local Base = {}
function Base:update(dt) error("update failed", 2) end
return Base
