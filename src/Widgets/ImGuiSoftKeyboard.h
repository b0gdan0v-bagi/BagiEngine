#pragma once

#include <BECore/MainWindow/TextInputRequest.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <CoreSDL/SDLWebTextInput.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// How much of the field's window a person keeps clear of the field's edge when it is scrolled into view, in ems (the font size): the caret is not glued to the keyboard
    inline constexpr float kKeyboardScrollMarginEm = 1.0f;

    /// The width of the area a field asks the platform for: the caret, as the SDL backend asks too (the platform reads the place of the line and not its length)
    inline constexpr float kImeCaretWidthUnits = 1.0f;

    /// What the window's text input is asked to do about the ImGui field that is typing
    CORE_ENUM(SoftKeyboardAction, uint8_t, None, Start, Move, Stop)

    /**
     * @brief The request an ImGui text field makes of the platform: the field's line at `InputPos` of @p data, a plain-text keyboard.
     *
     * @param origin the place of the viewport that holds the field in ImGui's screen units: with the multi-viewport ImGui's coordinates are the desktop's,
     * and the window's units start at its own corner. The area is in window units, as IMainWindow::StartTextInput takes it.
     */
    [[nodiscard]] TextInputRequest TextInputRequestOf(const ImGuiPlatformImeData& data, Vec2 origin);

    /**
     * @brief What to do with the window's text input when ImGui reports its IME data again.
     *
     * @param previousWantsText a field was typing at the report before
     * @param wantsText a field is typing now
     * @param gameFieldHasFocus a field of the game holds the text focus (UITextInput): it owns the keyboard, so ImGui's field letting go must not stop it
     * @param requestChanged the request differs from the one given last
     */
    [[nodiscard]] SoftKeyboardAction DecideTextInput(bool previousWantsText, bool wantsText, bool gameFieldHasFocus, bool requestChanged);

    /**
     * @brief How far to scroll a window's content down (negative: up) so that a field lies inside it with @p margin to spare.
     *
     * 0 when it is inside already; a field taller than the room gets its top edge in view.
     */
    [[nodiscard]] float ScrollToKeepVisible(float fieldTop, float fieldBottom, float windowTop, float windowBottom, float margin);

    /**
     * @brief What ImGui's text fields need of the platform, beyond what the SDL backend does: the kind and the place of the keyboard, and room for it.
     *
     * Install puts two hooks into the platform interface of the current ImGui context: the IME data hook asks the main window for text input with the field's
     * place (the SDL backend's own hook still runs, so SDL's text input starts as before), and the work-area hook answers the window's keyboard inset, so every
     * user of the main viewport's `WorkSize` (the Phone pages, popups, the palette, the toasts) ends above the keyboard two frames after it changes. Update
     * is called once per frame right after `ImGui::NewFrame` and scrolls the window that holds the field into view while the inset is set. Main thread, one
     * context at a time: the hooks find the instance through the platform interface's `Platform_ImeUserData`.
     */
    class ImGuiSoftKeyboard {
    public:
        /// Takes the hooks of the current context; Uninstall (also by the destructor) puts back what was there
        void Install();
        void Uninstall();
        ~ImGuiSoftKeyboard();

        /// Scrolls the field's window into view for a few frames after a field starts typing or the inset changes, and not otherwise: a person may scroll away
        void Update();

    private:
        static ImGuiSoftKeyboard* Current();
        static void OnImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data);
        static ImVec4 OnWorkAreaInsets(ImGuiViewport* viewport);

        void HandleImeData(ImGuiViewport* viewport, const ImGuiPlatformImeData& data);
        [[nodiscard]] float ReadInset(const ImGuiViewport& viewport);

        void (*_previousImeData)(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*) = nullptr;
        ImVec4 (*_previousInsets)(ImGuiViewport*) = nullptr;
        void* _previousUserData = nullptr;
        ImGuiContext* _context = nullptr;  ///< the context the hooks are in; null while not installed
        bool _wantsText = false;
        Optional<TextInputRequest> _sent;
        ImGuiPlatformImeData _field;
        float _inset = 0.0f;  ///< what the work-area hook answered last, in window units
        int _scrollFramesLeft = 0;
    };

    /**
     * @brief Takes the events of the page's hidden input for ImGui's text field: the way a browser's soft keyboard types into the editor.
     *
     * Text goes to ImGui's character queue, Backspace and Enter are a key press. A composition is not shown (ImGui has no preedit display) and its text arrives
     * when it is committed. A closed keyboard cannot clear the field's activity from the middle of a frame, so it is kept for TakeClosed, which the widget asks
     * right after `NewFrame`. Works on the current ImGui context; main thread.
     */
    class ImGuiWebTextSink final : public IWebTextSink {
    public:
        /// A field of ImGui wants text and no field of the game holds the text focus (a game field owns the page's input then)
        [[nodiscard]] bool HasFocus() const override;
        void Text(StringView utf8) override;
        void Composition(StringView composition) override;
        void Backspace() override;
        void Enter() override;
        void Closed() override;

        /// true once after the keyboard closed; the caller ends the field's activity (`ImGui::ClearActiveID`), which leaves it with what was typed
        [[nodiscard]] bool TakeClosed();

    private:
        bool _closed = false;
    };

}  // namespace BECore
