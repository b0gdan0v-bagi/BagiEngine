#pragma once

#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ControlService;

    /**
     * @brief The running editor takes in the project files a restore wrote and removed, with or without a file watch
     *
     * @p written and @p removed are virtual paths. Assets are taken in as ReloadAsset() says, configs reloaded, and the scenes made anew when what
     * they are built from changed. Scripts are read again by a `script_reload` posted to @p service, which runs at its next Drain().
     * Not to be called while a scene updates or draws.
     *
     * @return an error when the scene file is one of the paths and gives no scene; the scenes then stand as before the call
     */
    [[nodiscard]] std::expected<void, String> TakeInRestoredFiles(ControlService& service, Span<const String> written, Span<const String> removed);

}  // namespace BECore
