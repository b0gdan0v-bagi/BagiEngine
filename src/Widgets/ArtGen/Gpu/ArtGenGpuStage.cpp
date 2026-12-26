#include "ArtGenGpuStage.h"

#include <cstdio>

namespace BECore {

    void FormatArtGenGpuStage(const ArtGenRun& run, ArtGenGpuPhase phase, char* out, size_t size) {
        if (run.state == ArtGenRunState::Running) {
            if (phase == ArtGenGpuPhase::Fetching) {
                std::snprintf(out, size, "Bringing the files back from My GPU machine");
            } else if (run.percent) {
                std::snprintf(out, size, "Made on My GPU machine: %d%%", static_cast<int>(*run.percent));
            } else {
                std::snprintf(out, size, "Made on My GPU machine");
            }
        } else if (phase == ArtGenGpuPhase::Sending) {
            std::snprintf(out, size, "Sending the order to My GPU machine");
        } else if (run.ahead && *run.ahead > 0) {
            std::snprintf(out, size, "Queued on My GPU machine, %d ahead", static_cast<int>(*run.ahead));
        } else {
            std::snprintf(out, size, "Queued on My GPU machine");
        }
    }

    void FormatArtGenGpuStage(const ArtGenSession& session, char* out, size_t size) {
        const ArtGenGpuClient* client = session.GetGpuClient();
        FormatArtGenGpuStage(session.GetRun(), client != nullptr ? client->GetOrder().phase : ArtGenGpuPhase::None, out, size);
    }

}  // namespace BECore
