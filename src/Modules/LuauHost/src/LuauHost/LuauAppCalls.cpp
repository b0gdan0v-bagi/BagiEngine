// The members of LuauBinding behind `bagi.audio`, `bagi.theme`, `bagi.quality` and `bagi.takeBack`: the services of the app that are no root of the control API
#include <BECore/Audio/AudioLevels.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/UI/UIThemes.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <cmath>
#include <lua.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

        int PushUnknownLevel(lua_State* state, int raise, StringView name) {
            return PushError(state, raise, ScriptStatus::not_found, Format("there is no audio level '{}' (master, sfx, music or ui)", ShownName(name)));
        }

    }  // namespace

    int LuauBinding::AudioVolume(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.audio.volume takes the name of a level");
        }
        const Optional<AudioLevelId> level = FindAudioLevel(*name);
        if (!level) {
            return PushUnknownLevel(state, kRaise, *name);
        }
        lua_pushnumber(state, GetAudioLevel(CoreManager::GetAudio(), *level)._volume);
        return 1;
    }

    int LuauBinding::AudioSetVolume(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || lua_type(state, 2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(state, 2))) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.audio.setVolume takes the name of a level and a number from 0 to 1");
        }
        const Optional<AudioLevelId> level = FindAudioLevel(*name);
        if (!level) {
            return PushUnknownLevel(state, kRaise, *name);
        }
        // Clamped as a double: one past the range of a float has no defined conversion
        SetAudioLevelVolume(CoreManager::GetAudio(), *level, static_cast<float>(std::clamp(lua_tonumber(state, 2), 0.0, 1.0)));
        return 0;
    }

    int LuauBinding::AudioMuted(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.audio.muted takes the name of a level");
        }
        const Optional<AudioLevelId> level = FindAudioLevel(*name);
        if (!level) {
            return PushUnknownLevel(state, kRaise, *name);
        }
        lua_pushboolean(state, GetAudioLevel(CoreManager::GetAudio(), *level)._muted);
        return 1;
    }

    int LuauBinding::AudioSetMuted(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || lua_type(state, 2) != LUA_TBOOLEAN) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.audio.setMuted takes the name of a level and a boolean");
        }
        const Optional<AudioLevelId> level = FindAudioLevel(*name);
        if (!level) {
            return PushUnknownLevel(state, kRaise, *name);
        }
        SetAudioLevelMuted(CoreManager::GetAudio(), *level, lua_toboolean(state, 2) != 0);
        return 0;
    }

    int LuauBinding::ThemeGet(lua_State* state) {
        const UIThemes& themes = CoreManager::GetUIThemes();
        const StringView theme = themes.GetThemes().empty() ? StringView("") : themes.GetTheme().ToStringView();
        lua_pushlstring(state, theme.data(), theme.size());
        return 1;
    }

    int LuauBinding::ThemeSet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.theme.set takes the name of a theme");
        }
        UIThemes& themes = CoreManager::GetUIThemes();
        // Found by its text among the themes there are: a name from a script is never interned
        for (const PoolString theme : themes.GetThemes()) {
            if (theme.ToStringView() == *name && themes.SetTheme(theme)) {
                return 0;
            }
        }
        return PushError(state, kRaise, ScriptStatus::not_found, Format("there is no theme '{}'", ShownName(*name)));
    }

    int LuauBinding::QualityGet(lua_State* state) {
        const PoolString level = QualityLevelName(CoreManager::GetRenderQuality().GetLevel());
        const StringView name = level.ToStringView();
        lua_pushlstring(state, name.data(), name.size());
        return 1;
    }

    int LuauBinding::QualitySet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.quality.set takes the name of a level");
        }
        const Optional<QualityLevel> level = FindQualityLevel(*name);
        if (!level) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("there is no quality level '{}' (low, medium or high)", ShownName(*name)));
        }
        CoreManager::GetRenderQuality().SetLevel(*level);
        return 0;
    }

    int LuauBinding::TakeBack(lua_State* state) {
        lua_pushboolean(state, CoreManager::GetLifecycle().TakeBack());
        return 1;
    }

}  // namespace BECore
