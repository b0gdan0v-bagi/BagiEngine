#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/ArtGen/Sources/ArtSourcesPanelModel.h>

namespace BECore::Tests {

    /// The Art Sources model over the session a test names, never the editor's: the widget keeps its models private
    class ArtSourcesPanelTestModel : public ArtSourcesPanelModel {
        BE_CLASS(ArtSourcesPanelTestModel)
    public:
        ArtSourcesPanelTestModel() {
            SetSession(session);
            instance = this;
        }

        ~ArtSourcesPanelTestModel() override {
            if (instance == this) {
                instance = nullptr;
            }
        }

        inline static ArtGenSession* session = nullptr;
        /// The model the hosted asset made last; null once it is gone
        inline static ArtSourcesPanelTestModel* instance = nullptr;
    };

}  // namespace BECore::Tests
