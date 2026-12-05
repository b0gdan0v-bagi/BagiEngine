#pragma once

#include <BECore/Math/Rect.h>

namespace BECore {

    /// What text input asks of the platform: where the edited field is, so the window of the input method and an on-screen keyboard can keep clear of it,
    /// and which keyboard suits it. The unit of the area is the receiver's: output pixels from a field (IUITextHandler), window units to a window
    struct TextInputRequest {
        Rect area;
        bool digitsOnly = false;

        [[nodiscard]] constexpr bool operator==(const TextInputRequest& other) const {
            return area.x == other.area.x && area.y == other.area.y && area.w == other.area.w && area.h == other.area.h && digitsOnly == other.digitsOnly;
        }
    };

}  // namespace BECore
