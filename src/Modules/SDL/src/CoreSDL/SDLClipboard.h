#pragma once

#include <BECore/Clipboard/IClipboardBackend.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <SDL3/SDL_keycode.h>

namespace BECore {

    /**
     * @brief Whether a key press is the paste shortcut: V with Cmd on Apple platforms, with Ctrl elsewhere.
     *
     * Shift is allowed (Ctrl+Shift+V pastes too); Alt and the other primary modifier are not (Win+V is the clipboard history of
     * Windows, Ctrl+V on a Mac is not paste), and a key repeat is not a new shortcut. Pure, so it runs, and is tested, on every platform.
     * In a browser build (no platform to ask) either of Cmd and Ctrl is the primary modifier, as the key handler of the page takes it.
     */
    bool IsPasteShortcut(SDL_Keycode key, SDL_Keymod mod, bool repeat);

    /// The integers the JavaScript of the browser backend writes for the outcome of a read (`StatusFromWebCode`)
    inline constexpr int kWebCodeOk = 0;
    inline constexpr int kWebCodeEmpty = 1;
    inline constexpr int kWebCodeRefused = 2;
    inline constexpr int kWebCodeUnavailable = 3;

    /// How long (ms) a read started by Ctrl/Cmd+V inside the key press may wait for the game to ask for it; a browser allows
    /// `readText` only inside a gesture (Safari does not take one made a frame later), so the page starts the read itself
    inline constexpr double kGestureReadWindowMs = 2000.0;

    /// The code of a web read that still runs
    inline constexpr int kWebCodePending = -1;

    /// How long (ms) after the keydown of Ctrl/Cmd+V a paste event of the page still belongs to that press; a paste from a menu comes later
    inline constexpr double kSamePressPasteMs = 1000.0;

    CORE_ENUM(PagePasteRoute, uint8_t, Emit, AnswerRead, Drop)

    /**
     * @brief What becomes of a paste event of the page, so that one press of the paste shortcut pastes once.
     *
     * The shortcut starts a read inside its press and the browser may send its `paste` event for the same press. @p msAfterShortcut is
     * how long after the press the event came (NaN: no read of a press waits for it), @p readCode the code of that read. A running read
     * takes the text of the event (AnswerRead), a read that has its text leaves the event nothing to bring (Drop), and an event with no
     * read, or with one that failed, is a paste of its own (Emit).
     */
    PagePasteRoute RoutePagePaste(double msAfterShortcut, int readCode);

    /// The status of a web code; a code that is none of the four is Refused
    ClipboardStatus StatusFromWebCode(int code);

    /// Whether a read started at @p startedMs is still good at @p nowMs: not in the future, not older than @p windowMs, no NaN.
    /// A read exactly @p windowMs old is fresh.
    bool IsGestureReadFresh(double nowMs, double startedMs, double windowMs);

    /// The answer for a code and a text; the text is kept only for Ok
    ClipboardText MakeWebClipboardText(int code, StringView text);

    /// The desktop clipboard: SDL_SetClipboardText / SDL_GetClipboardText. A read finishes at once (PollRead is true on the first call)
    class SDLClipboardBackend : public IClipboardBackend {
    public:
        /// True once SDL video is initialised: before that SDL has no clipboard
        [[nodiscard]] bool IsAvailable() const override;

        bool WriteText(StringView text) override;
        void BeginRead() override;
        bool PollRead(ClipboardText& out) override;

    private:
        String _writeBuffer;  ///< SDL wants a terminated string; kept so a write does not allocate again for the same size
    };

    /// The clipboard backend of this platform: the SDL one on the desktop, the page's navigator.clipboard in the browser
    IntrusivePtr<IClipboardBackend> MakePlatformClipboardBackend();

}  // namespace BECore
