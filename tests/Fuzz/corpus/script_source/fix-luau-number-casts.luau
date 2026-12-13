local b = buffer.create(8)
local huge, nan = 1e300, 0 / 0
local reaches = {
    function() return bit32.band(huge, 3), buffer.writeu32(b, 0, huge) end,
    function() return string.sub("abc", huge), table.unpack({ 1 }, huge, huge) end,
    function() return string.format("%d %x", huge, -huge) end,
    function() return string.pack("i4 I8", huge, -huge) end,
    function() return os.date("%Y", huge) end,
    function() return math.noise(huge), math.noise(nan) end,
    function() return next({}, huge) end,
    function() local t, k = { 1, 2 }, huge local v = t[k] t[k] = v t[nan] = 1 end,
}
for _, reach in ipairs(reaches) do
    pcall(reach)
end
return {}
