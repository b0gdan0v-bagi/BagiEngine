#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Types/Types.h>

namespace BECore {

    // A turn as a client of the control API may give it in place of the quaternion, a number about Z or the angles as a text.
    // Content files take neither.

    inline constexpr StringView kDegreeTurnForms = "a turn takes degrees: a number about Z or a text \"x,y,z\"";

    /// The turn of the three angles "x,y,z" (x pitch, y yaw, z roll); none when the text is not three finite numbers
    [[nodiscard]] Optional<Quat> ParseTurnText(StringView text);

}  // namespace BECore
