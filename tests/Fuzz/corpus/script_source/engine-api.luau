local Api = {}

function Api:start()
    local probe = bagi.root("probe")
    probe.i32 = probe.i32 + 1
    probe.leaf.label = "from a script"
    bagi.set(probe, "leaves[0].id", bagi.get(probe, "leaves[1].id"))
    local calls = bagi.root("calls")
    print(calls:Echo("text", "Auto"), calls:Maybe(nil), pcall(calls.Self, calls))
    local math_ = bagi.root("math")
    math_.spot = math_:Sum(vector.create(1, 2, 3), math_.spot)
    math_.tint = { r = 1, g = 2, b = 3, a = 4 }
    print(pcall(function() math_.serial = 1 end))
    print(pcall(function() probe.name = "a new text" end))
    print(self:component("probe") == probe, self:find("a/b", "math"))
    self:on("Ended", function() end)
    self:on(probe, "changed", function() end)
end

return Api
