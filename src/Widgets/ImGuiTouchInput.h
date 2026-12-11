#pragma once

#include <Widgets/TouchGesture.h>
#include <imgui.h>

union SDL_Event;

namespace BECore {

    /**
     * @brief What a finger needs of ImGui beyond a mouse: a drag that scrolls the window under it, a long press that is the right click, and no hover
     * left behind when it lifts.
     *
     * Everything here is behind `io.MouseSource == ImGuiMouseSource_TouchScreen`, so a mouse and the Desktop layout are unchanged; it is the touch source
     * and not the layout that turns it on. `Update` is called once per frame right after `ImGui::NewFrame`, before any window of the frame begins:
     * ImGui has read the frame's input by then and no item has seen it, so an item let go of here never sees the press go on.
     */
    class ImGuiTouchInput {
    public:
        /// Steps the gesture and applies it to the ImGui context of the calling thread
        void Update(ImGuiIO& io);

        /// Called after the SDL backend has taken @p event: the first finger's lift (a left button up of the synthesized touch mouse) is followed by the
        /// pointer leaving, so no item stays hovered under a lifted finger. Every other event, and a real mouse, is left alone
        static void OnSDLEvent(ImGuiIO& io, const SDL_Event& event);

        /**
         * @brief Called right after an item that uses its own finger drag (the viewport's image pans the camera with it): while the item is active under a
         * touch screen, the press is the item's, so `Update` neither releases the item nor looks for a window to scroll. Nothing for a mouse.
         *
         * A call at the item and not a list of ids in the adapter: the adapter stays ignorant of the editor's widgets, and `ItemKeepsDrag` already reads the
         * keys an item claims to tell a drag-type item from a click-type one.
         */
        static void KeepPress();

        [[nodiscard]] TouchPhase GetPhase() const {
            return _gesture.GetPhase();
        }

    private:
        /// Takes over, or gives back, the two settings of the mouse that a finger needs another value of
        void SwitchSource(ImGuiIO& io, bool touch);
        void StartScroll(const TouchStep& step);
        void FireLongPress(ImGuiIO& io);
        void Scroll(const TouchStep& step) const;

        TouchGesture _gesture;
        bool _touchSource = false;
        float _mouseDragThreshold = 0.0f;
        bool _mouseMoveFromTitleBarOnly = false;
        /// By id and not by pointer: a window that is closed during a drag simply stops scrolling
        ImGuiID _scrollWindowId = 0;
        /// The item under the finger keeps this press (a slider, a scrollbar, a window move...), so nothing scrolls until the finger is up
        bool _itemKeepsPress = false;
    };

}  // namespace BECore
