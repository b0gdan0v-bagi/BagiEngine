#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>

namespace BECore {

    /// `EditorConfig.xml`, what a product says about the start of its editor: `EditorLayoutWidget` and the Agent Chat read it. A product without a file of its own gets the engine's
    struct EditorConfig {
        BE_CLASS(EditorConfig)

        /// What the preference `Auto` stands for in this product; `Auto` here leaves it to the build (DefaultEditorLayout)
        BE_REFLECT_FIELD EditorLayoutChoice layout = EditorLayoutChoice::Auto;

        /// The product connects the Agent Chat's agent when the editor starts, as the Start button does, once per run
        BE_REFLECT_FIELD bool agentAutoConnect = false;
    };

    /// The product's `EditorConfig.xml` through the config layers; the defaults when the file is missing. The one reader of the layout widget and of the Agent Chat
    [[nodiscard]] EditorConfig ReadEditorConfig();

}  // namespace BECore
