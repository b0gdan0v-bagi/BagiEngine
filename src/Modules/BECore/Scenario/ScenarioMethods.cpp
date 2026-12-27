#include "ScenarioMethods.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scenario/ScenarioExpect.h>

namespace BECore {

    namespace {

        /// The whole of what a scenario can do. Not here: every writer of a file, `quit`, `stop`, `scenario_*`, and `imgui_input`, which reaches the
        /// editor's own panels and through them everything a person can
        constexpr StringView kScenarioMethods[] = {
            // Time and input
            "step", "run_until", "click_at", "drag_at", "wheel_at", "key_down", "key_up", "mouse_move", "input_action", "input_play", "input_state",
            // The UI and the scene
            "ui_tree", "ui_click", "ui_type", "ui_back", "scene_click", "scene_tree", "scene_find", "scene_get", "scene_pick",
            // The app
            "walk_to", "get_state", "set_state", "list_actions", "perform_action", "reset", "state_load", "script_state", "bindings_state", "audio_state", "get_property",
            // Reading the run
            "status", "frame_stats", "log_mark", "log_since", "screenshot", "viewport_screenshot", "set_window"};

    }  // namespace

    std::expected<void, String> CheckScenarioCall(StringView method, JsonView params) {
        bool isAllowed = false;
        for (const StringView allowed : kScenarioMethods) {
            isAllowed = isAllowed || allowed == method;
        }
        if (!isAllowed) {
            return std::unexpected("a scenario may not call \"{}\""_format(CutScenarioText(method)));
        }
        if (method == "state_load") {
            // A missing or mistyped path is the method's to refuse: a line may expect that
            String path;
            if (params.Find("path").value_or(JsonView{}).ReadText(path) && !IsConfinedVirtualPath(path)) {
                return std::unexpected("the path of \"state_load\" has to be a file inside the scenario's folder, not '{}'"_format(CutScenarioText(path)));
            }
        }
        return {};
    }

}  // namespace BECore
