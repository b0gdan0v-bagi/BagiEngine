#pragma once

#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <cstddef>

namespace BECore {

    /// Where a run in work on "My GPU machine" is (the queue, the machine, the way back), one line into @p out; no allocation
    void FormatArtGenGpuStage(const ArtGenRun& run, ArtGenGpuPhase phase, char* out, size_t size);

    /// The same for the run of @p session
    void FormatArtGenGpuStage(const ArtGenSession& session, char* out, size_t size);

}  // namespace BECore
