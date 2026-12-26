#include "EnvironmentPair.h"

namespace BECore {

    std::expected<void, String> CheckEnvironmentPair(const EnvironmentData& first, const EnvironmentData& second) {
        for (const EnvironmentData* sky : {&first, &second}) {
            if (std::expected<void, String> valid = sky->Validate(); !valid) {
                return valid;
            }
        }
        if (first.width != second.width || first.height != second.height || first.levelCount != second.levelCount) {
            return std::unexpected(Format("the skies are {} x {} with {} levels and {} x {} with {} levels: cook both from images of one size", first.width, first.height, first.levelCount,
                                          second.width, second.height, second.levelCount));
        }
        const uint32_t step = 1u << (first.levelCount - 1);
        if (first.height % step != 0) {
            return std::unexpected(Format("the skies are {} x {} and {} x {} with {} levels, which need a height divisible by {}: cook both from images with power-of-two sides", first.width,
                                          first.height, second.width, second.height, first.levelCount, step));
        }
        return {};
    }

    std::expected<EnvironmentPair, String> MakeEnvironmentPair(const EnvironmentData& first, const EnvironmentData& second) {
        if (std::expected<void, String> checked = CheckEnvironmentPair(first, second); !checked) {
            return std::unexpected(std::move(checked.error()));
        }
        EnvironmentPair pair{first.width, first.height * 2, first.levelCount, {}};
        pair.texels.reserve(first.texels.size() + second.texels.size());
        size_t offset = 0;
        for (uint32_t level = 0; level < first.levelCount; ++level) {
            const size_t components = static_cast<size_t>(HdrImageLevelSide(first.width, level)) * HdrImageLevelSide(first.height, level) * kHdrImageComponents;
            for (const EnvironmentData* sky : {&first, &second}) {
                pair.texels.insert(pair.texels.end(), sky->texels.begin() + offset, sky->texels.begin() + offset + components);
            }
            offset += components;
        }
        return pair;
    }

}  // namespace BECore
