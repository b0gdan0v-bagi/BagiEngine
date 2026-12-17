#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/DocumentControl.h>

namespace BECore {

    class ConfigManager;
    class ContentDocuments;
    class ControlService;
    class EditorDocuments;
    class Scene;
    class TextureLibrary;
    struct TextSettings;

    /// The library whose sprite names the check takes, asked on every request; null while there is none
    using TextureLibraryProvider = MoveOnlyFunction<const TextureLibrary*()>;

    /// The text settings whose font families the check takes, asked on every request; null while there are none
    using TextSettingsProvider = MoveOnlyFunction<const TextSettings*()>;

    /// The output size in pixels a canvas is laid out for when neither it nor its scene was ever drawn; empty while there is none
    using FallbackOutputProvider = MoveOnlyFunction<Optional<Vec2>()>;

    /// What `content_validate` reads. Each is asked on every request, and an empty one gives nothing
    struct ContentValidateSources {
        SceneProvider activeScene;
        /// Files are read through the file system of this manager
        ConfigManagerProvider configs;
        TextureLibraryProvider library;
        FallbackOutputProvider fallbackOutput;
        /// The documents the param `document` names, and the rows that tell a kind with no source from an unknown id. Both outlive the registration;
        /// without them no document is known
        ContentDocuments* documents = nullptr;
        const EditorDocuments* panels = nullptr;
        /// While it is empty or answers false the param `document` is `not_editor`
        EditorRunsProvider editorRuns;
        /// The scenes the param `project` checks; empty: the active scene alone
        SceneListProvider scenes;
        TextSettingsProvider text;
    };

    /**
     * @brief The counts of the findings that `content_validate` without `document` and `cook` gives for @p scene, over the same sources: @p configs, @p library, @p text and
     * @p fallbackOutput are each null or empty when the program has none, and what is missing counts as a warning, as it does there
     */
    [[nodiscard]] SceneSaveProblems CountSceneProblems(Scene& scene, ConfigManager* configs, const TextureLibrary* library, const TextSettings* text, Optional<Vec2> fallbackOutput);

    /**
     * @brief Registers the control API method `content_validate`: a check of content as a whole, which writes nothing
     *
     * Shapes, codes and what is checked: `.claude/rules/control-validate-api.md`. Registering twice replaces the handler.
     */
    void RegisterContentValidateControl(ControlService& service, ContentValidateSources sources);

}  // namespace BECore
