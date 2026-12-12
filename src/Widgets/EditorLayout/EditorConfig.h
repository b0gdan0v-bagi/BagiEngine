#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>

namespace BECore {

    /// `EditorConfig.xml`, what a product says about the start of its editor: `EditorLayoutWidget` reads it once. A product without a file of its own gets the engine's
    struct EditorConfig {
        BE_CLASS(EditorConfig)

        /// What the preference `Auto` stands for in this product; `Auto` here leaves it to the build (DefaultEditorLayout)
        BE_REFLECT_FIELD EditorLayoutChoice layout = EditorLayoutChoice::Auto;
    };

}  // namespace BECore
