#pragma once

#include <BECore/UI/UIElement.h>
#include <cstdint>

namespace BECore {

    class UIWindows;

    /**
     * @brief The windows of a screen: each direct child is a window whose id is its `name`, shown while `UIWindows` has that id open
     * (`<element type="UIWindowLayer" anchor="Stretch" dimColor="0,0,0,160">`).
     *
     * Showing is layout, like a tab page: a window that is not open gets `active.visible` false right after the variants, so draw, hit test, validator and transitions treat it as
     * hidden; an open one keeps what `visible` and the variants say. A closed window that still hides with its transition is drawn and takes no input. The layer owns no state of the app:
     * open and close through `CoreManager::GetUIWindows()`, and the next `UICanvasLayout::Update` notices.
     *
     * The children of the screen (`GetShownChildren`) are the windows in draw order (the one opened or raised last is drawn last, a closing one keeps its place) and one element of the layer's
     * own, the dim named `WindowDim`, under the top open window. The dim covers the canvas bounds and takes the input of everything below it; it is in no file and no `children`.
     */
    class UIWindowLayer : public UIElement {
        BE_CLASS(UIWindowLayer)
    public:
        UIWindowLayer() = default;
        ~UIWindowLayer() override = default;

        BE_REFLECT_FIELD UIColor dimColor{0, 0, 0, 160};  ///< with no alpha the dim is not seen and still takes the input
        BE_REFLECT_FIELD float dimFade = 0.2f;            ///< seconds the dim fades in and out; 0 or less: no fade
        BE_REFLECT_FIELD PoolString preview;              ///< a window to show while the scenes are edited and none of the layer is open, to see and place it

        [[nodiscard]] UIWindowLayer* AsWindowLayer() override {
            return this;
        }
        [[nodiscard]] const UIWindowLayer* AsWindowLayer() const override {
            return this;
        }

        [[nodiscard]] Span<const IntrusivePtr<UIElement>> GetShownChildren() const override {
            return {_shown.data(), _shown.size()};
        }

        /// The layout's step, right after `active` was reset from the variants: orders the windows after @p windows, hides the closed ones and places the dim. A window that was closed
        /// and opened again since the last call shows anew, from @p now; while @p editing nothing animates, as no game time passes there
        void ArrangeWindows(const UIWindows& windows, bool editing, double now);

        /// The layout's step after the tree was laid out: the dim covers @p bounds, not only the rect of the layer
        void CoverBounds(const Rect& bounds);

        /// The dim element, null before the first layout
        [[nodiscard]] const UIElement* GetDim() const {
            return _dim.Get();
        }

        /// @p window is a direct child that is not open: hidden, or on its way out
        [[nodiscard]] bool IsClosed(const UIElement& window) const;

    protected:
        /// Resolves the colour fields of this control (UIElement::ApplyTheme): `dimColor`
        void ApplyTheme(UIThemes& themes) override;

    private:
        struct Window {
            IntrusivePtr<UIElement> element;
            uint32_t serial = 0;      ///< `UIOpenWindow::serial` while open
            bool open = false;        ///< `UIWindows` had it open at the last arrangement
            bool keepsPlace = false;  ///< scratch of ArrangeWindows: it stayed open since the arrangement before
        };

        void MakeDim();
        /// Makes `_windows` hold every child once, keeping the order of those it had
        void FollowChildren();
        /// The first child named @p id, null for none or an empty id
        [[nodiscard]] UIElement* FindChild(PoolString id) const;
        /// Takes `_opened` into `_windows`: closed windows keep their place, what stayed open refills its places in stack order, the rest goes on top
        void Reorder(bool editing, double now);
        void PlaceDim(bool editing);

        Vector<Window> _windows;                 ///< the children in draw order
        Vector<Window> _opened;                  ///< scratch of ArrangeWindows: the open windows of this layer, the bottom one first
        Vector<Window> _reordered;               ///< scratch of Reorder
        Vector<IntrusivePtr<UIElement>> _shown;  ///< `_windows` and the dim
        IntrusivePtr<UIElement> _dim;
        IntrusivePtr<UIElement> _dimAnchor;  ///< the window that closed last: while none is open the dim fades out under it
        bool _dimmed = false;
    };

}  // namespace BECore
