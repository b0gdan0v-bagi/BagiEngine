#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief @p text as it may leave the device: @p homeFolder as `~` and the value of a `token=`, in any case of letters, as `***`
     *
     * A text cut inside the home folder's path, so that it ends with a part of it that reaches into its last component, ends with `~`
     * instead. A JSON text stays valid JSON.
     */
    [[nodiscard]] String ScrubTelemetryText(StringView text, StringView homeFolder);

}  // namespace BECore
