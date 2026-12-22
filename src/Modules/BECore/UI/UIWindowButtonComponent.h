#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/UI/UIComponent.h>

namespace BECore {

    /**
     * @brief A click opens and closes windows of `UIWindows` with no code of an app (`<component type="UIWindowButtonComponent" close="shop" open="details"/>`).
     *
     * It closes `close` first and opens `open` then, either one may be empty. A disabled element (the `disabled` of a `UIInputClicker` beside it, or of its group) does neither. It goes with or
     * without a clicker: the clicker's action is emitted as ever.
     */
    class UIWindowButtonComponent : public UIComponent {
        BE_CLASS(UIWindowButtonComponent)
    public:
        UIWindowButtonComponent() = default;
        ~UIWindowButtonComponent() override = default;

        BE_REFLECT_FIELD PoolString open;   ///< the window a click opens
        BE_REFLECT_FIELD PoolString close;  ///< the window a click closes, before `open` opens

        void OnClick(UIElement& owner) override;
        [[nodiscard]] bool MakesInteractive() const override;
    };

}  // namespace BECore
