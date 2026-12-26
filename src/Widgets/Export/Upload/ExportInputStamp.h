#pragma once

#include <BECore/File/Path.h>
#include <cstdint>

namespace BECore {

    /// The saved files a package is made of, as they stood at one moment: equal stamps say that none was saved, added, removed or renamed between them
    struct ExportInputStamp {
        uint64_t files = 0;
        /// Over the path, the size and the time of writing of each file
        uint64_t digest = 0;

        [[nodiscard]] bool operator==(const ExportInputStamp&) const = default;
    };

    /// The stamp of the project in @p project: its content, the settings and the files a platform's package takes. What an export writes (`dist/`) is no part of it
    [[nodiscard]] ExportInputStamp ReadExportInputStamp(const Path& project);

}  // namespace BECore
