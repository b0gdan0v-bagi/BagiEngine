#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/NamedRegistry.h>
#include <BECore/Utils/Singleton.h>

namespace BECore {

    /// Draws one slot inside the window the interpreter has begun
    using PanelSlotDraw = MoveOnlyFunction<void()>;

    /// The registration of one slot (`NamedRegistry::Handle`): unregisters it when destroyed and must not outlive the registry. A name registered again
    /// replaces the drawer and invalidates the older handle of that name
    using PanelSlotHandle = NamedRegistry<PanelSlotDraw>::Handle;

    /**
     * @brief The hand-written drawers a `PanelSlot` element of an asset calls by name
     *
     * For what the format cannot say (a viewport-like control, a chart). Main thread only, so no lock. Names are `String`s looked up as text, never
     * interned: a name comes from an asset file.
     */
    class PanelSlots : public Singleton<PanelSlots> {
    public:
        PanelSlots() = default;

        /// Registers @p draw under @p name; a slot of the same name is replaced (logged once)
        [[nodiscard]] PanelSlotHandle Register(StringView name, PanelSlotDraw draw);

        /// The drawer of @p name, or null. Valid until the next Register or Unregister, never kept past the call that uses it
        [[nodiscard]] PanelSlotDraw* Find(StringView name);

    private:
        NamedRegistry<PanelSlotDraw> _slots{"PanelSlots"};
    };

}  // namespace BECore
