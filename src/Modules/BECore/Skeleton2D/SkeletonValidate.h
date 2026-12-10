#pragma once

#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief Checks a skeleton read from a file and says what is wrong with the first fault, or nothing when it is whole.
     *
     * A skeleton that passes can be indexed without a check: every index is in range, every float is finite, every list has the size its
     * partner needs and the key times rise (`Skeleton2D/CLAUDE.md`, "The validator"). The sentence is one short line, so a name of the file
     * in it is cut (`UIText::Excerpt`). Pure: no service, so any thread may call it.
     */
    [[nodiscard]] std::expected<void, String> ValidateSkeleton(const SkeletonData& data);

}  // namespace BECore
