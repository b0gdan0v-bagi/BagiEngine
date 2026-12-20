#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentCheck.h>

namespace BECore {

    class ContentFindings;
    class Scene;

    /**
     * @brief Adds to @p findings what is wrong with @p scene: what its element in SceneConfig loses at a load, what a save of it could not keep or a load
     * of the save would not give back, broken references of its authored nodes and of the screens of their canvases, instances whose node file does not
     * load, and the layout of those canvases
     *
     * Writes no file and leaves the cached SceneConfig as it is: the save runs on a copy. Of the scene it changes only what a save makes again, the list
     * it writes: a canvas is measured in a probe of its layout (`UICanvasComponent::ProbeLayout`). What is checked: `.claude/rules/control-validate-api.md`.
     */
    void ValidateSceneContent(Scene& scene, const ContentCheckSources& sources, ContentFindings& findings);

    /**
     * @brief Adds to @p findings what is wrong with @p text, the text of the node file of @p ref: what a load of it refuses, does not know or drops of the
     * instances it nests, broken references of its nodes and of the screens of their canvases, instances whose node file does not load and, with `cook`,
     * what its cook finds
     *
     * Nothing is wired into a scene or written. The `node` of a finding is the path below the file's node and its `id` 0. A node or component reference
     * that names nothing in the file alone is a warning, not an error. No canvas is laid out: one `Unchecked` warning when there is one.
     */
    void ValidateNodeFileContent(PoolString ref, StringView text, const ContentCheckSources& sources, ContentFindings& findings);

}  // namespace BECore
