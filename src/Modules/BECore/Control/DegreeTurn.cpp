#include "DegreeTurn.h"

#include <BECore/Math/QuatDegrees.h>
#include <BECore/Reflection/StrictText.h>

namespace BECore {

    Optional<Quat> ParseTurnText(StringView text) {
        Vec3 degrees;
        if (!StrictText::ParseTriple(text, degrees.x, degrees.y, degrees.z)) {
            return std::nullopt;
        }
        return QuatFromEulerDegrees(degrees);
    }

}  // namespace BECore
