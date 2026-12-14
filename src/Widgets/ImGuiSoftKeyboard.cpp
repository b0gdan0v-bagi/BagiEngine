#include "ImGuiSoftKeyboard.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <cmath>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// How many frames after a trigger the field is kept in view: the window shrinks one frame after ImGui reads the inset, and the scroll is clamped by the
        /// size the window had when it was set
        constexpr int kScrollSettleFrames = 4;

    }  // namespace

    TextInputRequest TextInputRequestOf(const ImGuiPlatformImeData& data, Vec2 origin) {
        return TextInputRequest{Rect(data.InputPos.x - origin.x, data.InputPos.y - origin.y, kImeCaretWidthUnits, data.InputLineHeight), false};
    }

    SoftKeyboardAction DecideTextInput(bool previousWantsText, bool wantsText, bool gameFieldHasFocus, bool requestChanged) {
        if (wantsText) {
            if (!previousWantsText) {
                return SoftKeyboardAction::Start;
            }
            return requestChanged ? SoftKeyboardAction::Move : SoftKeyboardAction::None;
        }
        if (previousWantsText && !gameFieldHasFocus) {
            return SoftKeyboardAction::Stop;
        }
        return SoftKeyboardAction::None;
    }

    float ScrollToKeepVisible(float fieldTop, float fieldBottom, float windowTop, float windowBottom, float margin) {
        if (!std::isfinite(fieldTop) || !std::isfinite(fieldBottom) || !std::isfinite(windowTop) || !std::isfinite(windowBottom) || !std::isfinite(margin)) {
            return 0.0f;
        }
        const float roomTop = windowTop + margin;
        const float roomBottom = windowBottom - margin;
        // A field that does not fit keeps its top edge: the first line is where the caret starts
        if (fieldBottom - fieldTop >= roomBottom - roomTop || fieldTop < roomTop) {
            return fieldTop - roomTop;
        }
        return fieldBottom > roomBottom ? fieldBottom - roomBottom : 0.0f;
    }

    ImGuiSoftKeyboard::~ImGuiSoftKeyboard() {
        Uninstall();
    }

    void ImGuiSoftKeyboard::Install() {
        if (_context != nullptr || ImGui::GetCurrentContext() == nullptr) {
            return;
        }
        ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
        _context = ImGui::GetCurrentContext();
        _previousImeData = platform.Platform_SetImeDataFn;
        _previousInsets = platform.Platform_GetWindowWorkAreaInsets;
        _previousUserData = platform.Platform_ImeUserData;
        platform.Platform_SetImeDataFn = &ImGuiSoftKeyboard::OnImeData;
        platform.Platform_GetWindowWorkAreaInsets = &ImGuiSoftKeyboard::OnWorkAreaInsets;
        platform.Platform_ImeUserData = this;
    }

    void ImGuiSoftKeyboard::Uninstall() {
        // The context may be gone already (the widget shuts ImGui down first): its hooks went with it
        if (_context != nullptr && ImGui::GetCurrentContext() == _context) {
            // A hook the backend replaced (its shutdown clears its own) is not ours to put back over it
            ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
            if (platform.Platform_SetImeDataFn == &ImGuiSoftKeyboard::OnImeData) {
                platform.Platform_SetImeDataFn = _previousImeData;
            }
            if (platform.Platform_GetWindowWorkAreaInsets == &ImGuiSoftKeyboard::OnWorkAreaInsets) {
                platform.Platform_GetWindowWorkAreaInsets = _previousInsets;
            }
            if (platform.Platform_ImeUserData == this) {
                platform.Platform_ImeUserData = _previousUserData;
            }
        }
        _context = nullptr;
        _wantsText = false;
        _sent.reset();
        _scrollFramesLeft = 0;
    }

    ImGuiSoftKeyboard* ImGuiSoftKeyboard::Current() {
        return static_cast<ImGuiSoftKeyboard*>(ImGui::GetPlatformIO().Platform_ImeUserData);
    }

    void ImGuiSoftKeyboard::OnImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
        ImGuiSoftKeyboard* const self = Current();
        if (self == nullptr) {
            return;
        }
        // Ours first: when the field starts typing, SDL's text input is started with the plain-text kind chosen here, and the backend's own start finds it on
        self->HandleImeData(viewport, *data);
        if (self->_previousImeData != nullptr) {
            self->_previousImeData(context, viewport, data);
        }
    }

    void ImGuiSoftKeyboard::HandleImeData(ImGuiViewport* viewport, const ImGuiPlatformImeData& data) {
        const Vec2 origin = viewport != nullptr ? Vec2(viewport->Pos.x, viewport->Pos.y) : Vec2();
        const TextInputRequest request = TextInputRequestOf(data, origin);
        const bool changed = !_sent || !(*_sent == request);
        const bool gameFieldHasFocus = CoreManager::GetUIInput().GetTextInput().HasFocus();
        const SoftKeyboardAction action = DecideTextInput(_wantsText, data.WantTextInput, gameFieldHasFocus, changed);
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (window) {
            switch (action) {
                case SoftKeyboardAction::Start:
                case SoftKeyboardAction::Move:
                    window->StartTextInput(request);
                    break;
                case SoftKeyboardAction::Stop:
                    window->StopTextInput();
                    break;
                case SoftKeyboardAction::None:
                    break;
            }
        }
        if (action == SoftKeyboardAction::Start) {
            _scrollFramesLeft = kScrollSettleFrames;
        }
        if (data.WantTextInput) {
            _sent = request;
            _field = data;
        } else {
            _sent.reset();
        }
        _wantsText = data.WantTextInput;
    }

    float ImGuiSoftKeyboard::ReadInset(const ImGuiViewport& viewport) {
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        float inset = window ? window->GetKeyboardInset() : 0.0f;
        // ImGui asserts on a negative inset, and the work area has nothing left past the viewport's own height
        inset = std::isfinite(inset) ? std::clamp(inset, 0.0f, viewport.Size.y) : 0.0f;
        if (inset != _inset) {
            _inset = inset;
            _scrollFramesLeft = kScrollSettleFrames;
        }
        return inset;
    }

    ImVec4 ImGuiSoftKeyboard::OnWorkAreaInsets(ImGuiViewport* viewport) {
        ImGuiSoftKeyboard* const self = Current();
        if (self == nullptr || viewport == nullptr) {
            return ImVec4();
        }
        ImVec4 insets = self->_previousInsets != nullptr ? self->_previousInsets(viewport) : ImVec4();
        // The keyboard is the main window's: another window of the multi-viewport has none
        if (viewport == ImGui::GetMainViewport()) {
            insets.w += self->ReadInset(*viewport);
        }
        return insets;
    }

    void ImGuiSoftKeyboard::Update() {
        if (_scrollFramesLeft <= 0) {
            return;
        }
        --_scrollFramesLeft;
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (_inset <= 0.0f || !_wantsText || g.ActiveIdWindow == nullptr) {
            return;
        }
        const ImGuiViewport* const main = ImGui::GetMainViewport();
        const float margin = kKeyboardScrollMarginEm * ImGui::GetFontSize();
        const float fieldTop = _field.InputPos.y;
        const float fieldBottom = fieldTop + _field.InputLineHeight;
        for (ImGuiWindow* window = g.ActiveIdWindow; window != nullptr; window = window->ParentWindow) {
            const bool isChild = (window->Flags & ImGuiWindowFlags_ChildWindow) != 0;
            // A child that cannot scroll shows the field as far as its parent does; a top-level window may become scrollable only when it shrinks next frame
            if (isChild && window->ScrollMax.y <= 0.0f) {
                continue;
            }
            float windowBottom = window->InnerRect.Max.y;
            if (window->Viewport == main) {
                windowBottom = std::min(windowBottom, main->Pos.y + main->Size.y - _inset);
            }
            const float delta = ScrollToKeepVisible(fieldTop, fieldBottom, window->InnerRect.Min.y, windowBottom, margin);
            if (delta != 0.0f) {
                ImGui::SetScrollY(window, window->Scroll.y + delta);
            }
            break;
        }
    }

    bool ImGuiWebTextSink::HasFocus() const {
        return ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput && !CoreManager::GetUIInput().GetTextInput().HasFocus();
    }

    void ImGuiWebTextSink::Text(StringView utf8) {
        const String text(utf8.data(), utf8.size());  // AddInputCharactersUTF8 wants a terminated string
        ImGui::GetIO().AddInputCharactersUTF8(text.c_str());
    }

    void ImGuiWebTextSink::Composition(StringView /*composition*/) {}

    void ImGuiWebTextSink::Backspace() {
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_Backspace, true);
        io.AddKeyEvent(ImGuiKey_Backspace, false);
    }

    void ImGuiWebTextSink::Enter() {
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_Enter, true);
        io.AddKeyEvent(ImGuiKey_Enter, false);
    }

    void ImGuiWebTextSink::Closed() {
        _closed = true;
    }

    bool ImGuiWebTextSink::TakeClosed() {
        return std::exchange(_closed, false);
    }

}  // namespace BECore
