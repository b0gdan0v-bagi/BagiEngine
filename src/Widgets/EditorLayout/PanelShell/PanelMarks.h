#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/Icons/IconsLucide.h>

namespace BECore {

    /// The width of the accent mark beside an open panel's tab or row, in the height of the font
    inline constexpr float kPanelOpenMarkWidthInEm = 0.2f;

    /// The glyph of a panel asset's `icon`, or a stand-in when `IconTable` has no such name
    [[nodiscard]] inline const char* PanelIconOrStandIn(StringView icon) {
        const char* const found = FindIcon(icon);
        return found != nullptr ? found : ICON_LC_APP_WINDOW;
    }

}  // namespace BECore
