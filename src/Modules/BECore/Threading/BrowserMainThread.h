#pragma once

#ifdef __EMSCRIPTEN__

#include <BECore/Assert/AssertMacros.h>
#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <emscripten/threading.h>

namespace BECore {

    /// The page (window, document, its scripts) is reachable from the main thread only, a Worker has no window. @p what names the caller
    inline void AssertBrowserMainThread([[maybe_unused]] StringView what) {
        ASSERT(emscripten_is_main_browser_thread(), Format("{} is used off the main thread", what).c_str());
    }

}  // namespace BECore

#endif
