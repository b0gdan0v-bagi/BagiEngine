#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/ThemeEditor/ThemeEditorPanelModel.h>

namespace BECore::Tests {

    /// The Theme Editor panel's model over the services of a test: the widget makes its models itself and gives a test no way in
    class ThemeEditorPanelTestModel : public ThemeEditorPanelModel {
        BE_CLASS(ThemeEditorPanelTestModel)
    public:
        ThemeEditorPanelTestModel() {
            // Null outside the asset test: the type registry's tests make every creatable type
            if (configs != nullptr) {
                SetServices(*configs, *files, *table);
                made = this;
            }
        }

        inline static ConfigManager* configs = nullptr;
        inline static const FileSystem* files = nullptr;
        inline static UIThemes* table = nullptr;
        /// The last model made over them
        inline static ThemeEditorPanelTestModel* made = nullptr;
    };

}  // namespace BECore::Tests
