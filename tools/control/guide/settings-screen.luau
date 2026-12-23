local Settings = {}

function Settings:start()
    if bagi.vars.get("sound") == nil then bagi.vars.set("sound", true) end
    if bagi.vars.get("volume") == nil then bagi.vars.set("volume", 7) end
    self:on("ActionEvent", self.onAction)
end

function Settings:onAction(event)
    if event.action == "SetSound" then
        bagi.vars.set("sound", event.value)
    elseif event.action == "SetVolume" then
        bagi.vars.set("volume", event.value)
    elseif event.action == "SaveName" then
        print("name:", bagi.vars.get("name", ""))
    end
end

return Settings
