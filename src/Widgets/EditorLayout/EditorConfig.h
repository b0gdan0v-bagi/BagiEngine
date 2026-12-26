#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>

namespace BECore {

    /// `EditorConfig.xml`, what a product says about the start of its editor: `EditorLayoutWidget` reads it. A product without a file of its own gets the engine's
    struct EditorConfig {
        BE_CLASS(EditorConfig)

        /// What the preference `Auto` stands for in this product; `Auto` here leaves it to the build (DefaultEditorLayout)
        BE_REFLECT_FIELD EditorLayoutChoice layout = EditorLayoutChoice::Auto;

        /// The workspace a first start applies, until the user's panels have been set, and `view.resetLayout` gives again; what is stored wins between the two.
        /// `Scene` and `Chat` give the start layout: the Viewport beside the chat column. `Agents` and `Chat` are not offered in a browser, which starts in
        /// Scene then. It may name a workspace of the app's `EditorWorkspaces.xml`
        BE_REFLECT_FIELD PoolString workspace = EnumUtils<EditorWorkspace>::ToPoolString(EditorWorkspace::Scene);
    };

    /// The product's `EditorConfig.xml` through the config layers; the defaults when the file is missing. The one reader, the layout widget
    [[nodiscard]] EditorConfig ReadEditorConfig();

    /// The workspace of @p catalog that @p config names; Scene, with a warning, for a name it lacks
    [[nodiscard]] WorkspaceId FindConfiguredWorkspace(const EditorConfig& config, const WorkspaceCatalog& catalog);

}  // namespace BECore
