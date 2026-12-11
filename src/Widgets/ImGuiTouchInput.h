#pragma once

#include <Widgets/TouchGesture.h>
#include <imgui.h>

namespace BECore {

    /**
     * @brief What a finger needs of ImGui beyond a mouse: a drag that scrolls the window under it.
     *
     * Everything here is behind `io.MouseSource == ImGuiMouseSource_TouchScreen`, so a mouse and the Desktop layout are unchanged; it is the touch source
     * and not the layout that turns it on. `Update` is called once per frame right after `ImGui::NewFrame`, before any window of the frame begins:
     * ImGui has read the frame's input by then and no item has seen it, so an item let go of here never sees the press go on.
     */
    class ImGuiTouchInput {
    public:
        /// Steps the gesture and applies it to the ImGui context of the calling thread
        void Update(ImGuiIO& io);

        [[nodiscard]] TouchPhase GetPhase() const {
            return _gesture.GetPhase();
        }

    private:
        /// Takes over, or gives back, the two settings of the mouse that a finger needs another value of
        void SwitchSource(ImGuiIO& io, bool touch);
        void StartScroll(const TouchStep& step);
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
