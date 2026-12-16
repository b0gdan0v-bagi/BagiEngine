#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/Workspaces.h>

namespace BECore {

    /// `EditorConfig.xml`, what a product says about the start of its editor: `EditorLayoutWidget` reads it. A product without a file of its own gets the engine's
    struct EditorConfig {
        BE_CLASS(EditorConfig)

        /// What the preference `Auto` stands for in this product; `Auto` here leaves it to the build (DefaultEditorLayout)
        BE_REFLECT_FIELD EditorLayoutChoice layout = EditorLayoutChoice::Auto;

        /// The workspace a first start shows, when the user has no `workspaces.json` yet (or one with no `active`); a stored choice wins. `Agents` and `Chat` are not offered in a browser,
        /// which starts in Scene then
        BE_REFLECT_FIELD EditorWorkspace workspace = EditorWorkspace::Scene;
    };

    /// The product's `EditorConfig.xml` through the config layers; the defaults when the file is missing. The one reader, the layout widget
    [[nodiscard]] EditorConfig ReadEditorConfig();

}  // namespace BECore
