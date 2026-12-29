#include "ArtGenGpuReplyRules.h"

#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>

namespace BECore {

    bool IsArtGenGpuSuccess(int status) {
        return status >= 200 && status < 300;
    }

    bool IsArtGenGpuTransient(int status) {
        return status < 200 || (status >= 300 && status < 400) || status >= 500 || status == kArtGenGpuStatusTimeout || status == kArtGenGpuStatusTooMany;
    }

    bool IsArtGenGpuLost(int status) {
        return status == kArtGenGpuStatusNotFound || status == kArtGenGpuStatusGone;
    }

    String ArtGenGpuSaid(const ArtGenGpuReply& reply) {
        String detail = ReadArtGenGpuRefusal(reply.body);
        return detail.empty() ? Format("the server answered HTTP {}", reply.status) : detail;
    }

    std::chrono::seconds ArtGenGpuBackoff::Next() {
        std::chrono::seconds delay = kArtGenGpuFirstRetry;
        for (uint32_t i = 0; i < _failures && delay < kArtGenGpuMaxRetry; ++i) {
            delay *= 2;
        }
        ++_failures;
        return std::min(delay, kArtGenGpuMaxRetry);
    }

}  // namespace BECore
