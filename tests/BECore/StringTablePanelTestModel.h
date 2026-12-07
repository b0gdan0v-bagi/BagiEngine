#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/StringTable/StringTablePanelModel.h>

namespace BECore::Tests {

    /// The String Table panel's model over the services of a test: the widget makes its models itself and gives a test no way in
    class StringTablePanelTestModel : public StringTablePanelModel {
        BE_CLASS(StringTablePanelTestModel)
    public:
        StringTablePanelTestModel() {
            // Null outside the asset test: the type registry's tests make every creatable type
            if (configs != nullptr) {
                SetServices(*configs, *files, *table);
                made = this;
            }
        }

        inline static ConfigManager* configs = nullptr;
        inline static const FileSystem* files = nullptr;
        inline static UIStrings* table = nullptr;
        /// The last model made over them
        inline static StringTablePanelTestModel* made = nullptr;
    };

}  // namespace BECore::Tests
