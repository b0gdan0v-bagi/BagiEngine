#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ConfigManager;
    class FileSystem;

    /// Error codes of `scene_save` beyond ControlErrors and SceneControlErrors
    namespace SceneSaveControlErrors {
        inline constexpr StringView kSaveFailed = "save_failed";
    }  // namespace SceneSaveControlErrors

    /// What `content_validate` finds in the scene that was saved, counted
    struct SceneSaveProblems {
        BE_CLASS(SceneSaveProblems)

        BE_REFLECT_FIELD uint32_t errors = 0;
        BE_REFLECT_FIELD uint32_t warnings = 0;
    };

    /// The answer of `scene_save`. `scene` looks at the pooled name of the scene
    struct SceneSaveAnswer {
        BE_CLASS(SceneSaveAnswer)

        /// The real file that was written: the content overlay's when one is set
        BE_REFLECT_FIELD String file;
        /// What the writer could not keep as it was, a line each (WriteSceneToConfig)
        BE_REFLECT_FIELD Vector<String> notes;
        /// False when the file lives only as long as the program does: a web page keeps it in its memory
        BE_REFLECT_FIELD bool persistent = true;
        /// What the check of content finds in the scene as it was saved; left out when the program has no such check. The save is made all the same
        BE_REFLECT_FIELD Optional<SceneSaveProblems> problems;
        BE_REFLECT_FIELD TextView scene;
        /// Present (true) when AreProjectNotesStale
        BE_REFLECT_FIELD Optional<bool> notesStale;
    };

    /// The manager whose `SceneConfig` the method saves into, asked on every request; null while there is none
    using ConfigManagerProvider = MoveOnlyFunction<ConfigManager*()>;

    /// Counts the findings of the check of content in @p scene (without a cook); lives in `Widgets/`, which `Scene/` must not include, so the program hands it in
    using SceneProblemsProvider = MoveOnlyFunction<SceneSaveProblems(Scene&)>;

    /**
     * @brief The save of a client that `scene_save` and the scene document share: SaveSceneToConfig of @p scene into the manager of @p configs, then
     * SceneEvents::SceneSavedEvent
     *
     * @return The notes of the writer, or `save_failed` with nothing sent
     */
    [[nodiscard]] std::expected<Vector<String>, ControlError> SaveSceneForClient(Scene& scene, ConfigManagerProvider& configs);

    /**
     * @brief Registers the control API method that saves a scene: `scene_save`, the scene of @p activeScene into its `<scene>` of `SceneConfig` by SaveSceneToConfig, as the editor's Save writes it.
     *
     * After the write it sends SceneEvents::SceneSavedEvent, then asks @p problems (when set) about the scene for the answer's `problems`; a scene that does not check
     * clean is saved anyway. The answer's `notesStale` asks @p files,
     * which must outlive the registration; none: never set. Shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handler.
     */
    void RegisterSceneSaveControl(ControlService& service, SceneProvider activeScene, ConfigManagerProvider configs, SceneProblemsProvider problems = {}, const FileSystem* files = nullptr);

}  // namespace BECore
