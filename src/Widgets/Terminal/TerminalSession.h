#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Terminal/TerminalScreen.h>
#include <Widgets/Terminal/TerminalView.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    struct TerminalKeyStroke;

    /// What `Update` takes from the program in one call: a flood costs the frame this much and no more, the rest waits in the PTY's buffer
    inline constexpr size_t kTerminalFrameOutputBytes = 64 * 1024;

    inline constexpr uint32_t kTerminalDefaultScrollbackLines = 2000;

    struct TerminalSessionOptions {
        /// The program and its arguments (`PtyOptions::arguments`)
        Vector<String> arguments;
        /// `PtyOptions::verbatimArguments`
        bool verbatimArguments = false;
        String workingDirectory;
        /// Added to the inherited environment; `TERM` and `COLORTERM` are added here unless named
        Vector<Pair<String, String>> environment;
        /// Inherited variables not passed on (`PtyOptions::removedVariablePrefixes`)
        Vector<String> removedVariablePrefixes;
        uint16_t rows = 24;
        uint16_t cols = 80;
        uint32_t scrollbackLines = kTerminalDefaultScrollbackLines;
        uint32_t killGraceMs = kDefaultPtyKillGraceMs;
        /// Called on the PTY's thread when the program wrote something or ended: wake the main loop
        MoveOnlyFunction<void()> onActivity;
    };

    CORE_ENUM(TerminalSessionPhase, uint8_t, NotStarted, Running, Exited, Failed)

    struct TerminalSessionState {
        TerminalSessionPhase phase = TerminalSessionPhase::NotStarted;
        int exitCode = 0;  ///< `Exited`: the code, negative for the signal that ended the program
        String message;    ///< `Failed`: why the program did not start
    };

    /**
     * @brief A program in a pseudo-terminal, its screen and the rows to draw: `PtyProcess`, `TerminalScreen` and `TerminalView` together.
     *
     * No ImGui. Main thread only; the PTY's thread is inside `PtyProcess` and never touches the screen. A session is started once and
     * again with `Start` (the old program is hung up, the screen is new). After the program ends, or when it did not start, the screen
     * keeps its last picture and the typing and mouse calls do nothing.
     *
     * The destructor and `Start` wait for a program that still runs, up to the kill grace. A caller that must not wait takes it out with
     * `HangUp` first.
     */
    class TerminalSession {
    public:
        TerminalSession() = default;
        TerminalSession(const TerminalSession&) = delete;
        TerminalSession& operator=(const TerminalSession&) = delete;

        /// Starts the program; the state tells whether it did (`Running` or `Failed`)
        void Start(TerminalSessionOptions options);

        /**
         * @brief Moves what the program wrote into the screen (at most `kTerminalFrameOutputBytes`), learns that it ended and brings the view
         * up to date. A frame calls it; before any start it does nothing.
         */
        void Update();

        /// Hangs the program up and gives it away without waiting for its end: the session has none after it and its screen stays. The
        /// caller drains it and destroys it once `GetExitCode` answers. Null when no program runs
        [[nodiscard]] UniquePtr<PtyProcess> HangUp();

        /// Changes the size of the screen and of the window the program sees (SIGWINCH), only when it differs from the current one
        void Resize(uint16_t rows, uint16_t cols);

        /// Typing, while the program runs: each also returns the view to the live screen. See `TerminalScreen`, and
        /// `EncodeTerminalStroke` for the strokes the Windows console takes in its own sequence
        void SendText(StringView utf8, uint8_t modifiers = 0);
        void SendKey(TerminalKey key, uint8_t modifiers = 0);
        void Paste(StringView text);

        /// The mouse, while the program runs (`Off` and nothing sent otherwise); the view stays where it is. See `TerminalScreen`
        [[nodiscard]] TerminalMouseMode GetMouseMode() const;
        bool SendMouseMove(uint16_t row, uint16_t col, uint8_t modifiers = 0);
        bool SendMouseButton(uint16_t row, uint16_t col, TerminalMouseButton button, bool pressed, uint8_t modifiers = 0);

        /// Scrolls the view back (positive) or forward (negative) by lines; clamped to the scrollback
        void Scroll(int32_t lines);

        [[nodiscard]] const TerminalSessionState& GetState() const {
            return _state;
        }

        [[nodiscard]] const TerminalView& GetView() const {
            return _view;
        }

        /// Null before the first start
        [[nodiscard]] const TerminalScreen* GetScreen() const {
            return _screen.get();
        }

    private:
        /// Writes @p stroke as the console of this platform takes it; false when what the screen writes is right
        bool SendForConsole(const TerminalKeyStroke& stroke);

        TerminalSessionState _state;
        UniquePtr<TerminalScreen> _screen;
        /// After `_screen`: it ends first, and its thread never reaches the screen
        UniquePtr<PtyProcess> _pty;
        TerminalView _view;
        uint32_t _scrollOffset = 0;
    };

}  // namespace BECore
