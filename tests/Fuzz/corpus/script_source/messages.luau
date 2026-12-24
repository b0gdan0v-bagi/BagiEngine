local Talk = {}

function Talk:start()
    self:listen("ping", self.onPing)
    self:emit("ping", 1, "two", { three = 3 }, vector.create(1, 2, 3), nil)
    print(pcall(self.emit, self, ""), pcall(self.listen, self, "ping", 5))
    coroutine.wrap(function() self:emit("ping", 3, self) end)()
end

function Talk:onPing(n, ...)
    if n < 4 then
        self:emit("ping", n + 1, ...)
    end
end

return Talk
