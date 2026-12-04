#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentReferences.h>

namespace BECore {

    class ConfigManager;
    class ContentFindings;
    class Scene;

    /// What a check of a scene reads besides the scene, and what it was asked to do
    struct SceneCheckSources {
        ContentReferenceSources references;
        /// The manager whose SceneConfig holds the scene; null: the file is not looked at
        const ConfigManager* configs = nullptr;
        /// The output size in pixels a canvas that has no layout is laid out for while the scene never drew; empty: there is none
        Optional<Vec2> fallbackOutput;
        /// Whether the form a save writes is cooked in memory too (DocumentCook.h)
        bool cook = false;
    };

    /**
     * @brief Adds to @p findings what is wrong with @p scene: what its element in SceneConfig loses at a load, what a save of it could not keep or a load
     * of the save would not give back, broken references of its authored nodes and of the screens of their canvases, instances whose node file does not
     * load, and the layout of those canvases
     *
     * Writes no file and leaves the cached SceneConfig as it is: the save runs on a copy. Of the scene it changes only what a draw and a save make
     * again: the layout of its canvases and the list a save writes. What is checked: `.claude/rules/control-validate-api.md`.
     */
    void ValidateSceneContent(Scene& scene, const SceneCheckSources& sources, ContentFindings& findings);

}  // namespace BECore
