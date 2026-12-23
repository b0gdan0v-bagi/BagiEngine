#include "FrameReportPage.h"

#ifdef __EMSCRIPTEN__

#include <BECore/Logger/LogEvent.h>
#include <BECore/Profiler/FrameStats/FrameReport.h>
#include <cstdlib>
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>

// The JavaScript of EM_ASM calls this runtime function; EM_ASM code does not pull it in by itself
EM_JS_DEPS(bagi_frame_report, "$stringToNewUTF8");

namespace BECore {

    UniquePtr<FrameReport> ReadPageFrameReport() {
        // The JavaScript makes the copy with malloc
        char* const query = static_cast<char*>(EM_ASM_PTR({ return stringToNewUTF8(window.location.search); }));
        const auto frames = FrameReport::FramesOfQuery(query != nullptr ? query : "");
        std::free(query);
        if (!frames) {
            LOG_WARNING("Frame report: {}", frames.error());
            return nullptr;
        }
        return *frames ? MakeUnique<FrameReport>(**frames) : nullptr;
    }

}  // namespace BECore

#endif  // __EMSCRIPTEN__
