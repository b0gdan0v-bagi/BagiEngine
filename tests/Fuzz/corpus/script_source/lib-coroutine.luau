local function count(n)
    for i = 1, n do
        coroutine.yield(i)
    end
    return "done"
end
local thread = coroutine.create(count)
while coroutine.status(thread) ~= "dead" do
    coroutine.resume(thread, 3)
end
for value in coroutine.wrap(count), 3 do
    if value == "done" then
        break
    end
end
coroutine.close(coroutine.create(count))
print(coroutine.running(), coroutine.isyieldable(), pcall(coroutine.wrap(function() error("inside") end)))
return {}
