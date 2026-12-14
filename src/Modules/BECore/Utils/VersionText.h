#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The numbers of a `MAJOR.MINOR.PATCH` text, most significant first
    using VersionNumbers = Array<uint32_t, 3>;

    /// None for a text that is not three numbers with a dot between them and nothing else
    [[nodiscard]] Optional<VersionNumbers> ParseVersion(StringView text);

    /// Whether @p version is above the engine version this program was built as
    [[nodiscard]] bool IsNewerThanEngine(const VersionNumbers& version);

}  // namespace BECore
