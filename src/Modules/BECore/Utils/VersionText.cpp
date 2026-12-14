#include "VersionText.h"

#include <BECore/Utils/EngineVersion.h>

namespace BECore {

    Optional<VersionNumbers> ParseVersion(StringView text) {
        VersionNumbers numbers{};
        const char* at = text.data();
        const char* const end = at + text.size();
        for (size_t i = 0; i < numbers.size(); ++i) {
            if (i > 0) {
                if (at == end || *at != '.') {
                    return std::nullopt;
                }
                ++at;
            }
            const auto [parsedEnd, error] = std::from_chars(at, end, numbers[i]);
            if (error != std::errc{}) {
                return std::nullopt;
            }
            at = parsedEnd;
        }
        if (at != end) {
            return std::nullopt;
        }
        return numbers;
    }

    bool IsNewerThanEngine(const VersionNumbers& version) {
        const VersionNumbers own{kEngineVersionMajor, kEngineVersionMinor, kEngineVersionPatch};
        return std::lexicographical_compare(own.begin(), own.end(), version.begin(), version.end());
    }

}  // namespace BECore
