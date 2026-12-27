#include "RunMode.h"

namespace BECore {

    RunMode ResolveRunMode(RunMode requested) {
        if (requested == RunMode::Editor && !kEditorBuilt) {
            LOG_WARNING("Run mode: Editor requested, but this build has no editor (BE_WITH_EDITOR=OFF), starting in Play mode");
            return RunMode::Play;
        }
        return requested;
    }

    std::expected<RunMode, String> RequestedRunMode(RunMode fileMode, Span<const String> args) {
        Optional<RunMode> flag;
        for (const String& arg : args) {
            const StringView argument(arg.data(), arg.size());
            Optional<RunMode> asked;
            if (argument == RunModeArguments::kEditor) {
                asked = RunMode::Editor;
            } else if (argument == RunModeArguments::kPlay) {
                asked = RunMode::Play;
            }
            if (asked && flag && *flag != *asked) {
                return std::unexpected(Format("{} and {} together: pick one run mode", RunModeArguments::kEditor, RunModeArguments::kPlay));
            }
            if (asked) {
                flag = asked;
            }
        }
        return flag.value_or(fileMode);
    }

    RunMode OtherRunMode(RunMode mode) {
        return mode == RunMode::Editor ? RunMode::Play : RunMode::Editor;
    }

    PoolString GetWidgetsConfigName(RunMode mode) {
        if (mode == RunMode::Play) {
            return "PlayWidgetsConfig"_intern;
        }
        return "WidgetsConfig"_intern;
    }

    bool IsEngineChord(SDL_Keycode expected, SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        if (repeat || key != expected || (mod & kEditorToggleForbiddenMods) != 0) {
            return false;
        }
        for (const SDL_Keymod required : kEditorToggleRequiredMods) {
            if ((mod & required) == 0) {
                return false;
            }
        }
        return true;
    }

    bool IsEditorToggle(SDL_Keycode key, SDL_Keymod mod, bool repeat) {
        return IsEngineChord(kEditorToggleKey, key, mod, repeat);
    }

}  // namespace BECore
