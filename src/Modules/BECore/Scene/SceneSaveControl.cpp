#include "SceneSaveControl.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneSaveControl.gen.hpp>

namespace BECore {

    namespace {

        void HandleSceneSave(ControlCall& call, SceneProvider& activeScene, ConfigManagerProvider& configManager, SceneProblemsProvider& problems) {
            Scene* const scene = activeScene ? activeScene() : nullptr;
            if (scene == nullptr) {
                call.Fail(SceneControlErrors::kNoScene, "there is no active scene");
                return;
            }
            auto notes = SaveSceneForClient(*scene, configManager);
            if (!notes) {
                call.Fail(notes.error());
                return;
            }
            SceneSaveAnswer answer;
            // Asked after the save: with a content overlay the config has moved to the copy
            answer.file = String(configManager()->GetConfigFilePath(ConfigNames::scene).View());
            answer.notes = std::move(*notes);
            answer.persistent = kSavedFilesPersist;
            if (problems) {
                answer.problems = problems(*scene);
            }
            answer.scene = TextView(scene->GetName().ToStringView());
            call.ReplyObject(answer);
        }

    }  // namespace

    std::expected<Vector<String>, ControlError> SaveSceneForClient(Scene& scene, ConfigManagerProvider& configs) {
        ConfigManager* const manager = configs ? configs() : nullptr;
        if (manager == nullptr) {
            return std::unexpected(MakeControlError(SceneSaveControlErrors::kSaveFailed, "there is no config manager"));
        }
        auto notes = SaveSceneToConfig(*manager, scene);
        if (!notes) {
            return std::unexpected(MakeControlError(SceneSaveControlErrors::kSaveFailed, String(notes.error())));
        }
        SceneEvents::SceneSavedEvent::Emit(&scene);
        return std::move(*notes);
    }

    void RegisterSceneSaveControl(ControlService& service, SceneProvider activeScene, ConfigManagerProvider configs, SceneProblemsProvider problems) {
        service.RegisterHandler(
            "scene_save", [scene = std::move(activeScene), manager = std::move(configs), counts = std::move(problems)](ControlCall& call) mutable { HandleSceneSave(call, scene, manager, counts); });
        service.DescribeMethod("scene_save", {"Saves the active scene into its SceneConfig file, as the Save of the program's editor does; node files are not written", {}});
    }

}  // namespace BECore
