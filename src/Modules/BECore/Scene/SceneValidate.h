#pragma once

namespace BECore {

    class ContentFindings;
    class Scene;
    struct ContentReferenceSources;

    /**
     * @brief Adds to @p findings what is wrong in the authored nodes of @p scene: broken references of their components and of the screens of their
     * canvases, and instances whose node file does not load
     *
     * Changes nothing in the scene. Generated subtrees are left out, and without `sources.files` everything that reads a file
     * (`.claude/rules/control-validate-api.md`).
     */
    void ValidateSceneContent(Scene& scene, const ContentReferenceSources& sources, ContentFindings& findings);

}  // namespace BECore
