#pragma once

#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class ControlService;
    class TextureLibrary;

    /// The library whose sprite names the check takes, asked on every request; null while there is none
    using TextureLibraryProvider = MoveOnlyFunction<const TextureLibrary*()>;

    /// What `content_validate` reads. Each is asked on every request, and an empty one gives nothing
    struct ContentValidateSources {
        SceneProvider activeScene;
        /// Files are read through the file system of this manager
        ConfigManagerProvider configs;
        TextureLibraryProvider library;
    };

    /**
     * @brief Registers the control API method `content_validate`: a check of content as a whole, which writes nothing
     *
     * Shapes, codes and what is checked: `.claude/rules/control-validate-api.md`. Registering twice replaces the handler.
     */
    void RegisterContentValidateControl(ControlService& service, ContentValidateSources sources);

}  // namespace BECore
