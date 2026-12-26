#pragma once

namespace BECore {

    /**
     * @brief Whether the cursor is hidden and locked for the mouse look of the game. `CoreManager::GetCursorCapture()`. Main thread only
     *
     * The game only asks (Request); the host and the window say whether it may be (SetGranted, SetFocused). The state only holds: the provider of the window
     * events makes the window match IsInEffect(). The contract: `CLAUDE.md` of this folder, "Cursor capture".
     */
    class CursorCapture {
    public:
        /// The wish of the game, a script or the control API; a change asks for a frame, which applies it
        void Request(bool captured);
        /// The leave of whoever shows the game, given by default: the editor's viewport takes it over
        void SetGranted(bool granted) {
            _granted = granted;
        }
        /// Whether the person's keyboard focus is in a window of the program
        void SetFocused(bool focused) {
            _focused = focused;
        }

        [[nodiscard]] bool IsRequested() const {
            return _requested;
        }
        [[nodiscard]] bool IsGranted() const {
            return _granted;
        }
        /// Requested, granted, focused, and the game gets input (`PlaySession::DropsGameInput`): a pause or the editing only suspends it
        [[nodiscard]] bool IsInEffect() const;

        /// As new, for the test environment
        void Reset() {
            *this = CursorCapture();
        }

    private:
        bool _requested = false;
        bool _granted = true;
        bool _focused = true;  // a run that hears of no window, as a headless one, keeps it
    };

}  // namespace BECore
