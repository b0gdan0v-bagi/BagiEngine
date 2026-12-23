#pragma once

#include <BECore/Types/Types.h>

#ifdef __EMSCRIPTEN__

namespace BECore {

    class FrameReport;

    /// The frame report the address of the page asks for (`?frame-report=N`); null without the parameter, or with a warning for a bad one
    [[nodiscard]] UniquePtr<FrameReport> ReadPageFrameReport();

}  // namespace BECore

#endif  // __EMSCRIPTEN__
