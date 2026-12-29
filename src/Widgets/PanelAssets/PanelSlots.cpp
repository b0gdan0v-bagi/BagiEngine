#include "PanelSlots.h"

namespace BECore {

    PanelSlotHandle PanelSlots::Register(StringView name, PanelSlotDraw draw) {
        return _slots.Register(name, std::move(draw));
    }

    PanelSlotDraw* PanelSlots::Find(StringView name) {
        PanelSlotDraw* const draw = _slots.Find(name);
        return draw != nullptr && *draw ? draw : nullptr;
    }

}  // namespace BECore
