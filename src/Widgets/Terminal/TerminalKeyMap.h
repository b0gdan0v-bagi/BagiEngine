#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Terminal/TerminalScreen.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// The modifier flags of `ImGuiIO` as they are (`KeyCtrl`, `KeyShift`, `KeyAlt`, `KeySuper`). With `ConfigMacOSXBehaviors` ImGui swaps
    /// the two keys: `ctrl` is Cmd and `super` is the Control key.
    struct TerminalImGuiMods {
        bool ctrl = false;
        bool shift = false;
        bool alt = false;
        bool super = false;
    };

    /**
     * @brief What one key press says to the program, when the press is not typed text.
     *
     * Either a `TerminalKey` (`isText` false) or one ASCII character that goes with its modifiers through `TerminalScreen::SendText`
     * (Ctrl + `c` is 0x03, Alt + `x` is ESC `x`).
     */
    struct TerminalKeyStroke {
        bool isText = false;
        TerminalKey key = TerminalKey::Enter;
        char text = 0;
        uint8_t modifiers = 0;  ///< kTerminalMod* bits
    };

    /// What parses the bytes a terminal writes: a tty hands them to the program, the Windows console turns them back into key presses
    CORE_ENUM(TerminalInputPlatform, uint8_t, Posix, Windows)

#if defined(SDL_PLATFORM_WINDOWS)
    inline constexpr TerminalInputPlatform kTerminalInputPlatform = TerminalInputPlatform::Windows;
#else
    inline constexpr TerminalInputPlatform kTerminalInputPlatform = TerminalInputPlatform::Posix;
#endif

    /// Room for a press and its release in the console's own input sequence
    inline constexpr size_t kTerminalEncodedStrokeBytes = 64;

    /// The modifiers the program sees: the Control key (Cmd is not one of them on macOS), Alt, Shift
    [[nodiscard]] uint8_t GetTerminalModifiers(const TerminalImGuiMods& mods, bool macBehaviors);

    /// The key that makes shortcuts of the operating system (Cmd on macOS, the Windows key elsewhere): a press with it held is never sent
    [[nodiscard]] bool HoldsTerminalCommandKey(const TerminalImGuiMods& mods, bool macBehaviors);

    /// Cmd+V on macOS, Ctrl+Shift+V elsewhere. Plain Ctrl+V stays the program's (0x16), and Ctrl+C is 0x03, never a copy.
    [[nodiscard]] bool IsTerminalPasteChord(ImGuiKey key, const TerminalImGuiMods& mods, bool macBehaviors);

    /**
     * @brief The stroke of a press of @p key with @p modifiers (`kTerminalMod*`), or none when the press is typed text or nothing.
     *
     * Named keys (Enter, Tab, Backspace, Escape, the arrows, Home, End, PageUp, PageDown, Insert, Delete, F1 to F12) always map and
     * carry the modifiers. A letter maps with Ctrl (a control character, Shift ignored) or Alt (an ESC prefix); Alt alone also maps the
     * digits and Space; Ctrl also maps Space, the digits and `- . / [ \ ]`. Where a legacy terminal has a byte for a Ctrl chord that
     * libvterm would not send (Ctrl + I, J, M, `[`, `-`, `/`), the stroke is that byte without Ctrl; a chord with no byte (Ctrl + `.`, a
     * digit, Ctrl + Alt + `[`) goes as CSI u. Everything else a person types arrives as characters, not as a key.
     */
    [[nodiscard]] Optional<TerminalKeyStroke> MapTerminalKey(ImGuiKey key, uint8_t modifiers);

    /**
     * @brief The bytes to write for @p stroke in place of what `TerminalScreen` writes for it, or none when those are right.
     *
     * The Windows console drops CSI u and looks a character up in the keyboard layout, so these strokes go as its own input sequence
     * (`CSI vk;scan;char;down;state;repeat _`), which names the key: Enter, Tab, Backspace and Escape with Shift or Ctrl, Ctrl with
     * anything but a letter, and Alt with a character. @p bracketedPaste (the program asked for it) marks a program that reads VT
     * sequences: the console hands it CSI u as written, and a key named to the console would lose its modifiers on the way back to bytes.
     * Ctrl + letter stays the legacy byte everywhere.
     *
     * Escape and Alt + Backspace are named whatever the program reads: after its first such sequence the console takes a lone ESC, or
     * ESC DEL, for the start of one more and holds it. Ctrl + Escape and Alt + Escape are the system's in the console and go as a plain Escape.
     */
    [[nodiscard]] Optional<FixedString<kTerminalEncodedStrokeBytes>> EncodeTerminalStroke(const TerminalKeyStroke& stroke, TerminalInputPlatform platform, bool bracketedPaste);

    /**
     * @brief Whether a frame with these modifiers that typed characters is AltGr typing them: Windows reports AltGr as Ctrl + Alt, so
     * the characters are what was meant and no stroke is.
     */
    [[nodiscard]] bool IsTerminalAltGrText(uint8_t modifiers, bool hasTypedCharacters, TerminalInputPlatform platform);

}  // namespace BECore
