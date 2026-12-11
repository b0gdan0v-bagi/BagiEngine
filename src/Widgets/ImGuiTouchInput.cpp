#include "ImGuiTouchInput.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <cfloat>
#include <cmath>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// The window a drag scrolls, the way the wheel finds its own: the one under the pointer, or the nearest parent while that is a child that cannot
        /// scroll along @p axis or does not scroll with the wheel
        ImGuiWindow* FindScrollWindow(const ImGuiContext& g, ImGuiAxis axis) {
            ImGuiWindow* window = g.HoveredWindow;
            while (window != nullptr && (window->Flags & ImGuiWindowFlags_ChildWindow) != 0 && (window->ScrollMax[axis] == 0.0f || (window->Flags & ImGuiWindowFlags_NoScrollWithMouse) != 0)) {
                window = window->ParentWindow;
            }
            if (window == nullptr || (window->Flags & (ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMouseInputs)) != 0) {
                return nullptr;
            }
            return window;
        }

        bool IsResizeItem(ImGuiWindow* window, ImGuiID id) {
            constexpr int kCorners = 4;
            for (int corner = 0; corner < kCorners; ++corner) {
                if (id == ImGui::GetWindowResizeCornerID(window, corner)) {
                    return true;
                }
            }
            for (const ImGuiDir border : {ImGuiDir_Left, ImGuiDir_Right, ImGuiDir_Up, ImGuiDir_Down}) {
                if (id == ImGui::GetWindowResizeBorderID(window, border)) {
                    return true;
                }
            }
            return false;
        }

        /// True when the pressed item uses the finger's travel itself, so a scroll must not take the press from it.
        /// A press on nothing, on a window's empty area, or on an item that only reacts to a click (a row, a button, a tree node, a menu item) is not.
        bool ItemKeepsDrag(const ImGuiContext& g) {
            const ImGuiID id = g.ActiveId;
            ImGuiWindow* window = g.ActiveIdWindow;
            if (id == 0 || window == nullptr) {
                return false;
            }
            // A window's empty area is the press ImGui turns into a move only on the title bar (the adapter asks for that), and into nothing else
            if (id == window->MoveId) {
                return g.MovingWindow != nullptr;
            }
            if (g.DragDropActive || g.ActiveIdHasBeenEditedBefore || g.ActiveIdSource != ImGuiInputSource_Mouse) {
                return true;
            }
            // Drags, sliders, text fields and scrollbars claim the arrows they would move by while they are active; a click-type item claims none
            if (g.ActiveIdUsingNavDirMask != 0 || g.InputTextState.ID == id) {
                return true;
            }
            // The chrome of a dock node (tabs, splitters, buttons) is drawn in its host window and moved by the finger
            if ((window->Flags & ImGuiWindowFlags_DockNodeHost) != 0) {
                return true;
            }
            return id == ImGui::GetWindowScrollbarID(window, ImGuiAxis_X) || id == ImGui::GetWindowScrollbarID(window, ImGuiAxis_Y) || IsResizeItem(window, id);
        }

        /// Lets the pressed item go so its release is no click. The press is put on the window under the finger instead when @p keepOthersIdle, as ImGui
        /// does for a press on a window it will not move: no other item is hovered while the finger drags, and it ends with the press. A long press needs
        /// the items hovered, or the context popup of the item under the finger would not open
        void ReleasePressedItem(ImGuiContext& g, bool keepOthersIdle) {
            ImGuiWindow* window = g.HoveredWindow;
            if (window == nullptr || !keepOthersIdle) {
                ImGui::ClearActiveID();
                return;
            }
            ImGui::SetActiveID(window->MoveId, window);
            ImGui::KeepAliveID(window->MoveId);
        }

    }  // namespace

    void ImGuiTouchInput::SwitchSource(ImGuiIO& io, bool touch) {
        if (touch == _touchSource) {
            return;
        }
        _touchSource = touch;
        if (touch) {
            _mouseDragThreshold = io.MouseDragThreshold;
            _mouseMoveFromTitleBarOnly = io.ConfigWindowsMoveFromTitleBarOnly;
            // The same distance as the gesture's, so that ImGui's own drag (a drag source, at the threshold) and this adapter agree on when a press is a drag.
            // A window moves by its title bar only: a drag on its empty area is a scroll
            io.MouseDragThreshold = kTouchDragThresholdUnits;
            io.ConfigWindowsMoveFromTitleBarOnly = true;
        } else {
            io.MouseDragThreshold = _mouseDragThreshold;
            io.ConfigWindowsMoveFromTitleBarOnly = _mouseMoveFromTitleBarOnly;
            _gesture.Reset();
            _itemKeepsPress = false;
            _scrollWindowId = 0;
        }
    }

    void ImGuiTouchInput::Update(ImGuiIO& io) {
        const bool touch = io.MouseSource == ImGuiMouseSource_TouchScreen;
        SwitchSource(io, touch);
        if (!touch) {
            return;
        }

        const TouchStep step = _gesture.Update({.down = io.MouseDown[0], .touch = true, .x = io.MousePos.x, .y = io.MousePos.y, .seconds = io.DeltaTime});
        if (step.phase == TouchPhase::Idle) {
            _itemKeepsPress = false;
            _scrollWindowId = 0;
            return;
        }
        if (step.scrollStarted) {
            StartScroll(step);
        } else if (step.phase == TouchPhase::Scrolling) {
            Scroll(step);
        } else if (step.longPressFired) {
            FireLongPress(io);
        }
    }

    void ImGuiTouchInput::FireLongPress(ImGuiIO& io) {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (ItemKeepsDrag(g)) {
            _itemKeepsPress = true;
        } else {
            ReleasePressedItem(g, false);
        }
        // The popup of a context menu opens on the right release over its item, wherever the editor or a game asks for it, so the long press is made that click.
        // ImGui trickles the two over two frames
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    }

    void ImGuiTouchInput::KeepPress() {
        if (ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen && ImGui::IsItemActive()) {
            ImGui::SetActiveIdUsingAllKeyboardKeys();
        }
    }

    void ImGuiTouchInput::OnSDLEvent(ImGuiIO& io, const SDL_Event& event) {
        if (event.type != SDL_EVENT_MOUSE_BUTTON_UP || event.button.which != SDL_TOUCH_MOUSEID || event.button.button != SDL_BUTTON_LEFT) {
            return;
        }
        // Queued behind the button up, which ImGui takes first: the click lands where the finger was, and the pointer leaves on a later frame
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }

    void ImGuiTouchInput::StartScroll(const TouchStep& step) {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (ItemKeepsDrag(g)) {
            _itemKeepsPress = true;
            return;
        }
        const ImGuiAxis axis = std::fabs(step.dx) > std::fabs(step.dy) ? ImGuiAxis_X : ImGuiAxis_Y;
        const ImGuiWindow* window = FindScrollWindow(g, axis);
        _scrollWindowId = window != nullptr ? window->ID : 0;
        ReleasePressedItem(g, true);
        Scroll(step);
    }

    void ImGuiTouchInput::Scroll(const TouchStep& step) const {
        if (_itemKeepsPress || _scrollWindowId == 0) {
            return;
        }
        ImGuiWindow* window = ImGui::FindWindowByID(_scrollWindowId);
        if (window == nullptr) {
            return;
        }
        // ImGui clamps the target at the window's next Begin, so a drag past the end does not wind up
        if (window->ScrollMax.x != 0.0f && step.dx != 0.0f) {
            ImGui::SetScrollX(window, window->Scroll.x - step.dx);
        }
        if (window->ScrollMax.y != 0.0f && step.dy != 0.0f) {
            ImGui::SetScrollY(window, window->Scroll.y - step.dy);
        }
    }

}  // namespace BECore
