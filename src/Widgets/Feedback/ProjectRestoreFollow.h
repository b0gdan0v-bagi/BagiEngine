#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;

    /**
     * @brief The running editor takes in the project files a restore wrote and removed, with or without a file watch
     *
     * @p written and @p removed are virtual paths. Cached assets are read again or evicted, configs reloaded, and the scenes made anew when what
     * they are built from changed. Scripts are read again by a `script_reload` posted to @p service, which runs at its next Drain().
     * Not to be called while a scene updates or draws.
     */
    void TakeInRestoredFiles(ControlService& service, Span<const String> written, Span<const String> removed);

}  // namespace BECore
