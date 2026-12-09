#include "DemoGameControl.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Demo/DemoGame.h>
#include <Demo/DemoNames.h>

namespace BECore::Demo {

    namespace {

        constexpr StringView kSwitchScene = "switch_scene";
        constexpr StringView kSetCount = "set_count";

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

        /// A listed `set_count`, its keys in alphabetical order: the argument, then `type`
        void WriteSetCount(JsonWriter& writer, uint32_t count) {
            writer.BeginObject();
            writer.Member("count", count);
            writer.Member("type", kSetCount);
            writer.EndObject();
        }

    }  // namespace

    std::expected<void, ControlError> DemoGameControl::WriteState(JsonWriter& writer) const {
        writer.BeginObject();
        const DemoStressScene* const stress = DemoStressNames::Find(ActiveSceneName());
        if (const Optional<uint32_t> count = _game.GetStressCount(); stress && count) {
            writer.Member("count", *count);
            writer.Member("maxCount", stress->cap);
        }
        writer.Member("scene", ActiveSceneName());
        writer.Key("scenes");
        writer.BeginArray();
        for (const auto& scene : CoreManager::GetSceneManager().GetScenes()) {
            if (DemoStressNames::IsOffered(scene->GetName())) {
                writer.Value(scene->GetName());
            }
        }
        writer.EndArray();
        writer.EndObject();
        return {};
    }

    std::expected<void, ControlError> DemoGameControl::WriteActions(JsonWriter& writer) const {
        const PoolString active = ActiveSceneName();
        writer.BeginArray();
        for (const auto& scene : CoreManager::GetSceneManager().GetScenes()) {
            if (scene->GetName() != active && DemoStressNames::IsOffered(scene->GetName())) {
                writer.BeginObject();
                writer.Member("scene", scene->GetName());
                writer.Member("type", kSwitchScene);
                writer.EndObject();
            }
        }
        const DemoStressScene* const stress = DemoStressNames::Find(active);
        if (const Optional<uint32_t> count = _game.GetStressCount(); stress && count) {
            const uint32_t half = *count / 2;
            const uint64_t twice = static_cast<uint64_t>(*count) * 2;
            if (half >= 1 && half != *count) {
                WriteSetCount(writer, half);
            }
            if (twice <= stress->cap) {
                WriteSetCount(writer, static_cast<uint32_t>(twice));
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
        if (StringView(*type) == kSetCount) {
            return SetCount(action, outcome);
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

        if (!DemoStressNames::IsOffered(scene->GetName())) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("the scene '{}' is not offered by this build", scene->GetName().ToStringView())));
        }
        _game.SwitchScene(scene->GetName());
        outcome.BeginObject();
        outcome.Member("scene", scene->GetName());
        outcome.EndObject();
        return {};
    }

    std::expected<void, ControlError> DemoGameControl::SetCount(JsonView action, JsonWriter& outcome) {
        const DemoStressScene* const stress = DemoStressNames::Find(ActiveSceneName());
        if (stress == nullptr || !_game.GetStressCount()) {
            return std::unexpected(MakeControlError(GameControlErrors::kIllegalAction, "set_count needs a stress scene with a count to show"));
        }
        const auto count = GetParamInt(action, "count");
        if (!count || *count < 1 || *count > static_cast<int64_t>(stress->cap)) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'count' has to be an integer from 1 to {}", stress->cap)));
        }
        _game.SetStressCount(static_cast<uint32_t>(*count));
        outcome.BeginObject();
        outcome.Member("count", *count);
        outcome.EndObject();
        return {};
    }

    std::expected<void, ControlError> DemoGameControl::Reset(JsonView /*options*/) {
        _game.SwitchScene(_game.GetSceneName());
        return {};
    }

}  // namespace BECore::Demo
