#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/EditorLayout/SingleRegistry.h>
#include <cstdint>

namespace BECore {

    /// A panel asset of the window kind `Bar`: draws its elements into the window the caller has begun
    class IPanelBar {
    public:
        virtual ~IPanelBar() = default;

        /// Draws the bar into the current window and emits the click it noted after the walk. Main thread, inside the caller's frame
        virtual void DrawBar() = 0;
    };

    class PanelBarsRegistry;

    /// The registration of a bar (`RegistrationHandle` in EditorLayout/SingleRegistry.h). A name registered again replaces the first, whose handle then
    /// unregisters nothing
    using PanelBarHandle = RegistrationHandle<PanelBarsRegistry>;

    /**
     * @brief The bars of the editor by the name of their asset, found by the C++ windows that draw them
     *
     * Menus and a toolbar sit inside a window or a popup that C++ begins, so the asset cannot own a window for them: the widget of the asset registers itself
     * here and `Draw("<asset name>")` is called where the bar belongs (a child, a popup, a menu bar or a slot of another bar). A name nobody registered draws
     * nothing, so a game whose `WidgetsConfig.xml` lacks the asset has an empty bar. Main thread only, so it takes no lock; names are held as text and never
     * interned.
     */
    class PanelBarsRegistry : public Singleton<PanelBarsRegistry> {
    public:
        PanelBarsRegistry() = default;

        /// Makes @p bar the one `Draw(name)` finds; it must outlive the handle. A bar registered under the name before is replaced (logged)
        [[nodiscard]] PanelBarHandle Register(StringView name, IPanelBar& bar);

        /// Draws the bar of @p name into the current window; false, and nothing drawn, when none is registered
        static bool Draw(StringView name);

    private:
        friend PanelBarHandle;

        struct Entry {
            IPanelBar* bar = nullptr;
            uint64_t token = 0;
        };

        void Unregister(uint64_t token);

        Map<String, Entry> _bars;
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
