#include "DegreeTurn.h"

#include <BECore/Math/QuatDegrees.h>
#include <BECore/Reflection/StrictText.h>

namespace BECore {

    Optional<Quat> ParseTurnText(StringView text) {
        Vec3 degrees;
        float* const angles[] = {&degrees.x, &degrees.y, &degrees.z};
        constexpr size_t kAngleCount = std::size(angles);
        for (size_t i = 0; i < kAngleCount; ++i) {
            const size_t comma = text.find(',');
            // The last number has no comma after it, the others have
            if ((comma == StringView::npos) != (i + 1 == kAngleCount)) {
                return std::nullopt;
            }
            if (StrictText::ParseNumber(text.substr(0, comma), *angles[i]) != StrictText::Status::Ok) {
                return std::nullopt;
            }
            text.remove_prefix(comma == StringView::npos ? text.size() : comma + 1);
        }
        return QuatFromEulerDegrees(degrees);
    }

}  // namespace BECore
