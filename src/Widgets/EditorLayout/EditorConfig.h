#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>

namespace BECore {

    /// `EditorConfig.xml`, what a product says about the start of its editor: `EditorLayoutWidget` reads it. A product without a file of its own gets the engine's
    struct EditorConfig {
        BE_CLASS(EditorConfig)

        /// What the preference `Auto` stands for in this product; `Auto` here leaves it to the build (DefaultEditorLayout)
        BE_REFLECT_FIELD EditorLayoutChoice layout = EditorLayoutChoice::Auto;

        /// Ignored: nothing connects at start. Kept one merge so a game's file that still says it loads; remove after the next merge
        BE_REFLECT_FIELD bool agentAutoConnect = false;
    };

    /// The product's `EditorConfig.xml` through the config layers; the defaults when the file is missing. The one reader, the layout widget
    [[nodiscard]] EditorConfig ReadEditorConfig();

}  // namespace BECore
