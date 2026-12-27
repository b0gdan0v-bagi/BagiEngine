#include "ViewportInput.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <EASTL/algorithm.h>
#include <SDL3/SDL.h>
#include <Widgets/SceneEditor/SceneSelection.h>

namespace BECore {

    namespace {

        // The ImGui button index (0 left, 1 right, 2 middle) to the SDL button
        constexpr Uint8 kSDLButtons[kViewportButtonCount] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE};

        // The `which` of the events of a real window for a touch and a pen, 0 for a mouse
        SDL_MouseID WhichOf(ViewportPointerSource source) {
            switch (source) {
                case ViewportPointerSource::Touch:
                    return SDL_TOUCH_MOUSEID;
                case ViewportPointerSource::Pen:
                    return SDL_PEN_MOUSEID;
                case ViewportPointerSource::Mouse:
                    break;
            }
            return 0;
        }

    }  // namespace

    ViewportInputMode EffectiveInputMode(ViewportInputMode chosen, bool editingScenes) {
        return editingScenes ? ViewportInputMode::Edit : chosen;
    }

    ViewportInputTarget ResolveTarget(ViewportInputMode mode, bool oneOffModifier) {
        const bool toGame = (mode == ViewportInputMode::Play) != oneOffModifier;
        return toGame ? ViewportInputTarget::Game : ViewportInputTarget::Editor;
    }

    bool IsBoxSelectDrag(float startX, float startY, float nowX, float nowY, float threshold) {
        return std::abs(nowX - startX) >= threshold || std::abs(nowY - startY) >= threshold;
    }

    uint32_t SelectionModifiersOf(bool ctrl, bool shift) {
        return (ctrl ? kSelectionModifierCtrl : 0u) | (shift ? kSelectionModifierShift : 0u);
    }

    void HoldBackTouchClick(ViewportPointerFrame& frame, bool tap) {
        constexpr int kLeft = 0;
        frame.clicked[kLeft] = tap;
        frame.released[kLeft] = tap;
        if (tap && frame.clicks[kLeft] == 0) {
            frame.clicks[kLeft] = 1;
        }
    }

    bool ViewportPointer::IsGameHeld() const {
        return eastl::any_of(std::begin(_held), std::end(_held), [](ViewportPressTarget held) { return held == ViewportPressTarget::Game; });
    }

    void ViewportPointer::Release(UIInput& uiInput) {
        for (int i = 0; i < kViewportButtonCount; ++i) {
            const bool game = _held[i] == ViewportPressTarget::Game;
            _held[i] = ViewportPressTarget::None;  // ahead of the dispatch, whose handlers may come back here
            if (game) {
                SDL_MouseButtonEvent button{};
                button.type = SDL_EVENT_MOUSE_BUTTON_UP;
                button.which = _which[i];
                button.button = kSDLButtons[i];
                button.down = false;
                button.x = kOffTheOutput;
                button.y = kOffTheOutput;
                uiInput.DispatchMouseButtonUp(button);
            }
        }
    }

    void ViewportPointer::PointAtNothing(UIInput& uiInput) {
        Release(uiInput);
        uiInput.EndHover(_hovering);
    }

    void ViewportPointer::Reset() {
        eastl::fill(std::begin(_held), std::end(_held), ViewportPressTarget::None);
    }

    void ViewportPointer::Abandon(InputMap& inputMap) {
        for (int i = 0; i < kViewportButtonCount; ++i) {
            if (_held[i] == ViewportPressTarget::Game) {
                inputMap.SetMouseButton(kSDLButtons[i], _which[i], false);
            }
        }
        Reset();
    }

    void ViewportPointer::Forward(const ViewportPointerFrame& frame, ViewportInputMode mode, bool oneOffModifier, UIInput& uiInput, const EditClickSink& editClickSink) {
        const SDL_MouseID which = WhichOf(frame.source);
        const bool editorHeld = eastl::any_of(std::begin(_held), std::end(_held), [](ViewportPressTarget held) { return held == ViewportPressTarget::Editor; });
        const bool hoverReachesGame = !editorHeld && ResolveTarget(mode, oneOffModifier) == ViewportInputTarget::Game;

        // A game press is followed to its release even when the pointer has left the image
        if (((frame.hovered && hoverReachesGame) || IsGameHeld()) && (frame.deltaX != 0.0f || frame.deltaY != 0.0f)) {
            SDL_MouseMotionEvent motion{};
            motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.which = which;
            motion.x = frame.x;
            motion.y = frame.y;
            motion.xrel = frame.deltaX;
            motion.yrel = frame.deltaY;
            for (int i = 0; i < kViewportButtonCount; ++i) {
                // The motion of a release frame goes before the up, so the button is still held in it, as in SDL's own: a handler takes a motion without it for a lost release
                if (frame.down[i] || (frame.released[i] && _held[i] == ViewportPressTarget::Game)) {
                    motion.state |= SDL_BUTTON_MASK(kSDLButtons[i]);
                }
            }
            const bool consumed = uiInput.DispatchMouseMotion(motion);
            if (frame.source != ViewportPointerSource::Touch) {
                _hovering = which;
                // While a capture is asked for and not in effect the person has the cursor back, and the game's view stands
                if (!consumed && !CoreManager::GetCursorCapture().IsRequested()) {
                    CoreManager::GetInputMap().AddMouseMovement(frame.moveX, frame.moveY);
                }
            }
        }

        for (int i = 0; i < kViewportButtonCount; ++i) {
            if (frame.hovered && frame.clicked[i]) {
                const ViewportInputTarget target = ResolveTarget(mode, oneOffModifier);
                if (target == ViewportInputTarget::Game) {
                    _held[i] = ViewportPressTarget::Game;
                    _which[i] = which;
                    SDL_MouseButtonEvent button{};
                    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                    button.which = which;
                    button.button = kSDLButtons[i];
                    button.down = true;
                    button.clicks = frame.clicks[i];
                    button.x = frame.x;
                    button.y = frame.y;
                    uiInput.DispatchMouseButtonDown(button);
                } else {
                    _held[i] = ViewportPressTarget::Editor;
                    if (editClickSink) {
                        editClickSink(ViewportEditClickEvent(frame.x, frame.y, static_cast<uint8_t>(i), frame.modifiers));
                    }
                }
            }

            // After the press: a press and a release in one frame are both seen
            if (frame.released[i] && _held[i] != ViewportPressTarget::None) {
                if (_held[i] == ViewportPressTarget::Game) {
                    SDL_MouseButtonEvent button{};
                    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
                    button.which = which;
                    button.button = kSDLButtons[i];
                    button.down = false;
                    button.x = frame.x;
                    button.y = frame.y;
                    uiInput.DispatchMouseButtonUp(button);
                }
                _held[i] = ViewportPressTarget::None;
            }
        }

        if (frame.hovered && hoverReachesGame && (frame.wheelX != 0.0f || frame.wheelY != 0.0f)) {
            SDL_MouseWheelEvent wheel{};
            wheel.type = SDL_EVENT_MOUSE_WHEEL;
            wheel.which = which;
            wheel.x = frame.wheelX;
            wheel.y = frame.wheelY;
            wheel.direction = SDL_MOUSEWHEEL_NORMAL;
            wheel.mouse_x = frame.x;
            wheel.mouse_y = frame.y;
            uiInput.DispatchMouseWheel(wheel);
        }
    }

}  // namespace BECore
