#include "DemoGameControl.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Demo/DemoGame.h>

namespace BECore::Demo {

    namespace {

        constexpr StringView kSwitchScene = "switch_scene";

        /// The name of the active scene; empty when none is
        PoolString ActiveSceneName() {
            const Scene* active = CoreManager::GetSceneManager().GetActiveScene();
            return active ? active->GetName() : PoolString();
        }

        /// The loaded scene called @p name, or null. The text is a client's, so it is compared and never interned
        const Scene* FindScene(StringView name) {
            for (const auto& scene : CoreManager::GetSceneManager().GetScenes()) {
                if (scene->GetName().ToStringView() == name) {
                    return scene.Get();
                }
            }
            return nullptr;
        }

    }  // namespace

    std::expected<void, ControlError> DemoGameControl::WriteState(JsonWriter& writer) const {
        writer.BeginObject();
        writer.Member("scene", ActiveSceneName());
        writer.Key("scenes");
        writer.BeginArray();
        for (const auto& scene : CoreManager::GetSceneManager().GetScenes()) {
            writer.Value(scene->GetName());
        }
        writer.EndArray();
        writer.EndObject();
        return {};
    }

    std::expected<void, ControlError> DemoGameControl::WriteActions(JsonWriter& writer) const {
        const PoolString active = ActiveSceneName();
        writer.BeginArray();
        for (const auto& scene : CoreManager::GetSceneManager().GetScenes()) {
            if (scene->GetName() != active) {
                writer.BeginObject();
                writer.Member("scene", scene->GetName());
                writer.Member("type", kSwitchScene);
                writer.EndObject();
            }
        }
        writer.EndArray();
        return {};
    }

    std::expected<void, ControlError> DemoGameControl::PerformAction(JsonView action, JsonWriter& outcome) {
        const auto type = RequireParamString(action, "type");
        if (!type) {
            return std::unexpected(type.error());
        }
        if (StringView(*type) != kSwitchScene) {
            return std::unexpected(MakeControlError(GameControlErrors::kIllegalAction, Format("unknown action type '{}'", ShownClientText(*type))));
        }
        const auto name = RequireParamString(action, "scene");
        if (!name) {
            return std::unexpected(name.error());
        }
        const Scene* scene = FindScene(*name);
        if (!scene) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("there is no scene '{}'", ShownClientText(*name))));
        }

        _game.SwitchScene(scene->GetName());
        outcome.BeginObject();
        outcome.Member("scene", scene->GetName());
        outcome.EndObject();
        return {};
    }

    std::expected<void, ControlError> DemoGameControl::Reset(JsonView /*options*/) {
        _game.SwitchScene(_game.GetSceneName());
        return {};
    }

}  // namespace BECore::Demo
