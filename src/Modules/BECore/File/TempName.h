#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The temp folder of the OS from its environment (the file layer knows none), empty when there is none
    [[nodiscard]] Path SystemTempFolder();

    /// A name that no other process, thread or call uses (`<process tag>.<n>`), for a file or a folder of this process
    [[nodiscard]] String UniqueName();

}  // namespace BECore
