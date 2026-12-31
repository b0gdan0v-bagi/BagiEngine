#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/SheetPanel/SheetPanelModel.h>

namespace BECore::Tests {

    /// The Sheet panel's model over the services of a test: the widget makes its models itself and gives a test no way in
    class SheetPanelTestModel : public SheetPanelModel {
        BE_CLASS(SheetPanelTestModel)
    public:
        SheetPanelTestModel() {
            // Null outside the asset test: the type registry's tests make every creatable type
            if (sheets != nullptr) {
                SetSources(*sheets, *files);
                made = this;
            }
        }

        inline static const SheetLibrary* sheets = nullptr;
        inline static const FileSystem* files = nullptr;
        /// The last model made over them
        inline static SheetPanelTestModel* made = nullptr;
    };

}  // namespace BECore::Tests
