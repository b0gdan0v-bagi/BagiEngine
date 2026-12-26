#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/ArtGen/Inbox/ArtInboxPanelModel.h>

namespace BECore::Tests {

    /// The Art Inbox model over the session and server a test names, never the editor's: the widget keeps its models private
    class ArtInboxPanelTestModel : public ArtInboxPanelModel {
        BE_CLASS(ArtInboxPanelTestModel)
    public:
        ArtInboxPanelTestModel() {
            ArtInboxPanelServices services;
            services.session = session;
            services.transport = std::move(transport);
            services.userDirectory = userDirectory;
            SetServices(std::move(services));
            instance = this;
        }

        ~ArtInboxPanelTestModel() override {
            if (instance == this) {
                instance = nullptr;
            }
        }

        inline static ArtGenSession* session = nullptr;
        inline static UniquePtr<IArtGenGpuTransport> transport;
        inline static String userDirectory;
        /// The model the hosted asset made last; null once it is gone
        inline static ArtInboxPanelTestModel* instance = nullptr;
    };

}  // namespace BECore::Tests
