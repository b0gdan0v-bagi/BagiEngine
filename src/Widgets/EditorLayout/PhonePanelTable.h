#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What a panel is in the Phone layout: Shown as the asset draws it, Simplified drawn with the blocks that need room left out, Hidden neither offered nor drawn.
    /// A Simplified asset hides those blocks with `visible="!layout.phone"` (the source `layout`, EditorLayoutSource.h)
    CORE_ENUM(PhonePolicy, uint8_t, Shown, Simplified, Hidden)

    /// A panel of the engine as the Phone layout lists it: the id it registers under (or the id of its asset), the name the bar shows, a Lucide icon name (IconTable.h) and its policy
    struct PhonePanelRow {
        PoolString id;
        StringView title;
        StringView icon;
        PhonePolicy policy = PhonePolicy::Shown;
    };

    /// The one table of the panels the Phone layout knows, in the order the bar offers them
    [[nodiscard]] Span<const PhonePanelRow> GetPhonePanelTable();

    /// The row of @p id, or null for a panel the table does not name (a game's)
    [[nodiscard]] const PhonePanelRow* FindPhonePanelRow(PoolString id);

    /// The policy of @p id; a panel the table lacks is Shown, so a game's panel is offered until the table says otherwise
    [[nodiscard]] PhonePolicy GetPhonePolicy(PoolString id);

}  // namespace BECore
