#include "ImGuiSoftKeyboard.h"

#include <BECore/Control/ControlWindowStatus.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <Widgets/ImGuiTheme.h>
#include <cmath>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// How many frames after a trigger the field is kept in view: the window shrinks one frame after ImGui reads the inset, and the scroll is clamped by the
        /// size the window had when it was set
        constexpr int kScrollSettleFrames = 4;

        float ClampInset(float inset, float room) {
            return std::isfinite(inset) ? std::clamp(inset, 0.0f, std::max(room, 0.0f)) : 0.0f;
        }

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

    ImVec4 MainWorkAreaInsets(const WindowInsets& safe, float keyboard, Vec2 windowSize, ImVec2 viewportSize) {
        const float scaleX = windowSize.x > 0.0f ? viewportSize.x / windowSize.x : 1.0f;
        const float scaleY = windowSize.y > 0.0f ? viewportSize.y / windowSize.y : 1.0f;
        const float left = ClampInset(safe.left * scaleX, viewportSize.x);
        const float top = ClampInset(safe.top * scaleY, viewportSize.y);
        const float right = ClampInset(safe.right * scaleX, viewportSize.x - left);
        const float bottom = ClampInset(std::max(safe.bottom, keyboard) * scaleY, viewportSize.y - top);
        return ImVec4(left, top, right, bottom);
    }

    float ScrollToKeepVisible(float fieldTop, float fieldBottom, float windowTop, float windowBottom, float margin) {
        if (!std::isfinite(fieldTop) || !std::isfinite(fieldBottom) || !std::isfinite(windowTop) || !std::isfinite(windowBottom) || !std::isfinite(margin)) {
            return 0.0f;
        }
        // A tight window keeps less around the field rather than cutting it
        const float spare = (windowBottom - windowTop) - (fieldBottom - fieldTop);
        const float kept = spare >= 0.0f ? std::min(margin, spare * 0.5f) : margin;
        const float roomTop = windowTop + kept;
        const float roomBottom = windowBottom - kept;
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
        _keyboardCovered = false;
        _sent.reset();
        _scrollFramesLeft = 0;
        _popup = 0;
        _popupDisplaced = false;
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
            _keyboardCovered = false;
        }
        if (data.WantTextInput) {
            _sent = request;
            _field = data;
        } else {
            _sent.reset();
        }
        _wantsText = data.WantTextInput;
    }

    ImVec4 ImGuiSoftKeyboard::ReadInsets(const ImGuiViewport& viewport) {
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (!window) {
            _inset = 0.0f;
            return ImVec4();
        }
        const Vec2 windowSize(static_cast<float>(window->GetWidth()), static_cast<float>(window->GetHeight()));
        // Only the finger's layout keeps off the screen's edges: a desktop window has no safe area worth the room
        const WindowInsets safe = GetActiveImGuiSizeProfile() == ImGuiSizeProfile::Touch ? SafeAreaInsets(window->GetSafeArea(), window->GetWidth(), window->GetHeight()) : WindowInsets{};
        const float keyboard = window->GetKeyboardInset();
        const float covered = MainWorkAreaInsets({}, keyboard, windowSize, viewport.Size).w;
        if (covered != _inset) {
            _inset = covered;
            _scrollFramesLeft = kScrollSettleFrames;
        }
        _keyboardCovered = _keyboardCovered || (_wantsText && covered > 0.0f);
        return MainWorkAreaInsets(safe, keyboard, windowSize, viewport.Size);
    }

    ImVec4 ImGuiSoftKeyboard::OnWorkAreaInsets(ImGuiViewport* viewport) {
        ImGuiSoftKeyboard* const self = Current();
        if (self == nullptr || viewport == nullptr) {
            return ImVec4();
        }
        ImVec4 insets = self->_previousInsets != nullptr ? self->_previousInsets(viewport) : ImVec4();
        // The keyboard and the safe area are the main window's: another window of the multi-viewport has none
        if (viewport == ImGui::GetMainViewport()) {
            const ImVec4 own = self->ReadInsets(*viewport);
            insets = ImVec4(insets.x + own.x, insets.y + own.y, insets.z + own.z, insets.w + own.w);
        }
        return insets;
    }

    void ImGuiSoftKeyboard::Update() {
        const IntrusivePtr<IMainWindow>& mainWindow = CoreManager::GetMainWindow();
        if (_keyboardCovered && _wantsText && mainWindow && !mainWindow->IsTextInputActive()) {
            _keyboardCovered = false;
            ImGui::ClearActiveID();
        }
        KeepPopupPlace();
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
        const float keyboardTop = main->Pos.y + main->Size.y - _inset;
        const float height = _field.InputLineHeight;
        float fieldTop = _field.InputPos.y;
        // Innermost first: a child shows the field inside itself, and a window around it then brings that place above the keyboard
        for (ImGuiWindow* window = g.ActiveIdWindow; window != nullptr; window = window->ParentWindow) {
            const bool isChild = (window->Flags & ImGuiWindowFlags_ChildWindow) != 0;
            const bool isPopup = !isChild && (window->Flags & ImGuiWindowFlags_Popup) != 0 && window->Viewport == main;
            // A child that cannot scroll shows the field as far as its parent does; a page may become scrollable only when it shrinks next frame
            if (!isChild || window->ScrollMax.y > 0.0f) {
                float windowBottom = window->InnerRect.Max.y;
                // A child that lies under the keyboard cannot lift the field above it by its own scroll, and a popup is lifted as a whole
                if (window->Viewport == main && !isPopup && (!isChild || keyboardTop - window->InnerRect.Min.y >= height)) {
                    windowBottom = std::min(windowBottom, keyboardTop);
                }
                float delta = ScrollToKeepVisible(fieldTop, fieldTop + height, window->InnerRect.Min.y, windowBottom, margin);
                if (isChild || isPopup) {
                    delta = std::clamp(window->Scroll.y + delta, 0.0f, window->ScrollMax.y) - window->Scroll.y;
                }
                if (delta != 0.0f) {
                    ImGui::SetScrollY(window, window->Scroll.y + delta);
                    fieldTop -= delta;
                }
            }
            if (isPopup) {
                const float move = ScrollToKeepVisible(fieldTop, fieldTop + height, main->WorkPos.y, keyboardTop, margin);
                if (move != 0.0f) {
                    ImGui::SetWindowPos(window, ImVec2(window->Pos.x, window->Pos.y - move));
                }
            }
            if (!isChild) {
                break;
            }
        }
    }

    void ImGuiSoftKeyboard::KeepPopupPlace() {
        if (_inset > 0.0f) {
            _popupDisplaced = _popup != 0;
            return;
        }
        if (_popupDisplaced) {
            // The work area is itself again a frame or two after the inset: until then ImGui pushes the popup back into it
            _popupDisplaced = _scrollFramesLeft > 0;
            if (ImGuiWindow* const popup = ImGui::FindWindowByID(_popup)) {
                ImGui::SetWindowPos(popup, _popupPlace);
            }
            return;
        }
        _popup = 0;
        ImGuiWindow* window = _wantsText ? ImGui::GetCurrentContext()->ActiveIdWindow : nullptr;
        while (window != nullptr && (window->Flags & ImGuiWindowFlags_ChildWindow) != 0) {
            window = window->ParentWindow;
        }
        if (window != nullptr && (window->Flags & ImGuiWindowFlags_Popup) != 0) {
            _popup = window->ID;
            _popupPlace = window->Pos;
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
