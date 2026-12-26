local Settings = {}

function Settings:start()
    self:apply()
    self:on("ActionEvent", self.onAction)
    self:on("BackEvent", self.onBack)
    print("theme: " .. bagi.theme.get())
end

-- The store keeps the choices between launches
function Settings:apply()
    local sound = bagi.store.get("sound", true)
    local volume = bagi.store.get("volume", 7)
    local dark = bagi.store.get("dark", false)
    bagi.vars.set("sound", sound)
    bagi.vars.set("volume", volume)
    bagi.vars.set("dark", dark)
    bagi.audio.setMuted("master", not sound)
    bagi.audio.setVolume("master", volume / 10)
    bagi.theme.set(if dark then "dark" else "light")
end

function Settings:onAction(event)
    if event.action == "SetSound" then
        bagi.store.set("sound", event.value == "true")
        self:apply()
    elseif event.action == "SetVolume" then
        bagi.store.set("volume", tonumber(event.value))
        self:apply()
    elseif event.action == "SetDark" then
        bagi.store.set("dark", event.value == "true")
        self:apply()
        print("theme: " .. bagi.theme.get())
    elseif event.action == "ShowPage" then
        bagi.vars.set("page", event.value)
    elseif event.action == "SaveName" then
        print("name:", bagi.vars.get("name", ""))
    end
end

-- Taken only while the settings page shows: a Back that nobody takes quits the app
function Settings:onBack()
    if bagi.vars.get("page") == "settings" then
        bagi.vars.set("page", "home")
        bagi.takeBack()
    end
end

return Settings
