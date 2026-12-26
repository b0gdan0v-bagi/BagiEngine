#include "TerminalKeyMap.h"

namespace BECore {

    namespace {

        struct NamedKey {
            ImGuiKey imguiKey;
            TerminalKey key;
        };

        constexpr NamedKey kNamedKeys[] = {
            {ImGuiKey_Enter, TerminalKey::Enter},
            {ImGuiKey_KeypadEnter, TerminalKey::Enter},
            {ImGuiKey_Tab, TerminalKey::Tab},
            {ImGuiKey_Backspace, TerminalKey::Backspace},
            {ImGuiKey_Escape, TerminalKey::Escape},
            {ImGuiKey_UpArrow, TerminalKey::Up},
            {ImGuiKey_DownArrow, TerminalKey::Down},
            {ImGuiKey_LeftArrow, TerminalKey::Left},
            {ImGuiKey_RightArrow, TerminalKey::Right},
            {ImGuiKey_Home, TerminalKey::Home},
            {ImGuiKey_End, TerminalKey::End},
            {ImGuiKey_PageUp, TerminalKey::PageUp},
            {ImGuiKey_PageDown, TerminalKey::PageDown},
            {ImGuiKey_Insert, TerminalKey::Insert},
            {ImGuiKey_Delete, TerminalKey::Delete},
            {ImGuiKey_F1, TerminalKey::F1},
            {ImGuiKey_F2, TerminalKey::F2},
            {ImGuiKey_F3, TerminalKey::F3},
            {ImGuiKey_F4, TerminalKey::F4},
            {ImGuiKey_F5, TerminalKey::F5},
            {ImGuiKey_F6, TerminalKey::F6},
            {ImGuiKey_F7, TerminalKey::F7},
            {ImGuiKey_F8, TerminalKey::F8},
            {ImGuiKey_F9, TerminalKey::F9},
            {ImGuiKey_F10, TerminalKey::F10},
            {ImGuiKey_F11, TerminalKey::F11},
            {ImGuiKey_F12, TerminalKey::F12},
        };

        struct CharacterKey {
            ImGuiKey imguiKey;
            char text;
        };

        /// The characters besides letters and digits that Ctrl turns into a stroke
        constexpr CharacterKey kCtrlCharacters[] = {
            {ImGuiKey_Space, ' '}, {ImGuiKey_Backslash, '\\'}, {ImGuiKey_LeftBracket, '['}, {ImGuiKey_RightBracket, ']'}, {ImGuiKey_Period, '.'},
        };

        constexpr int kLetterCount = ImGuiKey_Z - ImGuiKey_A + 1;
        constexpr int kDigitCount = ImGuiKey_9 - ImGuiKey_0 + 1;

        /// The byte of a legacy terminal for Ctrl + @p key where libvterm would send something else or has no key for it; 0 for none
        char LegacyControlByte(ImGuiKey key, bool alt) {
            switch (key) {
                case ImGuiKey_I:
                    return '\t';
                case ImGuiKey_J:
                    return '\n';
                case ImGuiKey_M:
                    return '\r';
                case ImGuiKey_LeftBracket:
                    // With Alt it would be ESC ESC, which no program tells from two presses of Escape
                    return alt ? '\0' : '\x1b';
                case ImGuiKey_Minus:
                case ImGuiKey_Slash:
                    return '\x1f';
                default:
                    return '\0';
            }
        }

        /// A key as the Windows console names it
        struct ConsoleKey {
            uint16_t virtualKey = 0;
            uint16_t character = 0;
            bool shift = false;  ///< the character needs Shift held
        };

        constexpr uint16_t kVirtualKeyBackspace = 0x08;
        constexpr uint16_t kVirtualKeyTab = 0x09;
        constexpr uint16_t kVirtualKeyEnter = 0x0D;
        constexpr uint16_t kVirtualKeyEscape = 0x1B;
        constexpr uint16_t kVirtualKeySpace = 0x20;
        constexpr uint16_t kVirtualKeyPeriod = 0xBE;
        constexpr uint16_t kVirtualKeyLeftBracket = 0xDB;
        constexpr uint16_t kVirtualKeyBackslash = 0xDC;
        constexpr uint16_t kVirtualKeyRightBracket = 0xDD;

        constexpr char kEscapeCharacter = '\x1b';

        constexpr uint16_t kCharacterBackspace = 0x08;
        constexpr uint16_t kCharacterLineFeed = 0x0A;
        constexpr uint16_t kCharacterDelete = 0x7F;

        constexpr unsigned kConsoleLeftAlt = 0x02;
        constexpr unsigned kConsoleLeftCtrl = 0x08;
        constexpr unsigned kConsoleShift = 0x10;

        /// Enter, Tab, Backspace and Escape: the other named keys are xterm sequences the console reads
        Optional<ConsoleKey> ConsoleNamedKey(TerminalKey key, bool ctrl) {
            switch (key) {
                case TerminalKey::Enter:
                    return ConsoleKey{kVirtualKeyEnter, ctrl ? kCharacterLineFeed : kVirtualKeyEnter};
                case TerminalKey::Tab:
                    return ConsoleKey{kVirtualKeyTab, kVirtualKeyTab};
                case TerminalKey::Backspace:
                    return ConsoleKey{kVirtualKeyBackspace, ctrl ? kCharacterDelete : kCharacterBackspace};
                case TerminalKey::Escape:
                    return ConsoleKey{kVirtualKeyEscape, kVirtualKeyEscape};
                default:
                    return std::nullopt;
            }
        }

        /// The key of a character a text stroke carries. A letter's and a digit's virtual key is its upper case ASCII code.
        Optional<ConsoleKey> ConsoleCharacterKey(char text, bool ctrl) {
            const uint16_t character = static_cast<uint16_t>(static_cast<unsigned char>(text));
            if (text >= 'a' && text <= 'z') {
                return ConsoleKey{static_cast<uint16_t>(character - 'a' + 'A'), character};
            }
            if (text >= 'A' && text <= 'Z') {
                return ConsoleKey{character, character, true};
            }
            if (text == ' ') {
                return ConsoleKey{kVirtualKeySpace, character};
            }
            // With Ctrl the console gives these keys no character
            const uint16_t typed = ctrl ? uint16_t{0} : character;
            if (text >= '0' && text <= '9') {
                return ConsoleKey{character, typed};
            }
            switch (text) {
                case '.':
                    return ConsoleKey{kVirtualKeyPeriod, typed};
                case '[':
                    return ConsoleKey{kVirtualKeyLeftBracket, typed};
                case '\\':
                    return ConsoleKey{kVirtualKeyBackslash, typed};
                case ']':
                    return ConsoleKey{kVirtualKeyRightBracket, typed};
                default:
                    return std::nullopt;
            }
        }

        TerminalKeyStroke TextStroke(char text, uint8_t modifiers) {
            TerminalKeyStroke stroke;
            stroke.isText = true;
            stroke.text = text;
            stroke.modifiers = modifiers;
            return stroke;
        }

    }  // namespace

    uint8_t GetTerminalModifiers(const TerminalImGuiMods& mods, bool macBehaviors) {
        const bool control = macBehaviors ? mods.super : mods.ctrl;
        uint8_t result = 0;
        result |= mods.shift ? kTerminalModShift : 0;
        result |= mods.alt ? kTerminalModAlt : 0;
        result |= control ? kTerminalModCtrl : 0;
        return result;
    }

    bool HoldsTerminalCommandKey(const TerminalImGuiMods& mods, bool macBehaviors) {
        return macBehaviors ? mods.ctrl : mods.super;
    }

    bool IsTerminalPasteChord(ImGuiKey key, const TerminalImGuiMods& mods, bool macBehaviors) {
        if (key != ImGuiKey_V || mods.alt) {
            return false;
        }
        return macBehaviors ? (mods.ctrl && !mods.super) : (mods.ctrl && mods.shift && !mods.super);
    }

    Optional<TerminalKeyStroke> MapTerminalKey(ImGuiKey key, uint8_t modifiers) {
        for (const NamedKey& named : kNamedKeys) {
            if (named.imguiKey == key) {
                TerminalKeyStroke stroke;
                stroke.key = named.key;
                stroke.modifiers = modifiers;
                return stroke;
            }
        }
        const bool ctrl = (modifiers & kTerminalModCtrl) != 0;
        const bool alt = (modifiers & kTerminalModAlt) != 0;
        const bool shift = (modifiers & kTerminalModShift) != 0;
        if (!ctrl && !alt) {
            return std::nullopt;
        }
        const uint8_t prefix = alt ? kTerminalModAlt : 0;
        if (ctrl) {
            // libvterm would send CSI u or nothing, and a shell reads neither: the byte goes as a character with no Ctrl left on it
            if (const char byte = LegacyControlByte(key, alt); byte != '\0') {
                return TextStroke(byte, prefix);
            }
        }
        if (key >= ImGuiKey_A && key < ImGuiKey_A + kLetterCount) {
            const char lower = static_cast<char>('a' + (key - ImGuiKey_A));
            if (ctrl) {
                return TextStroke(lower, kTerminalModCtrl | prefix);
            }
            return TextStroke(shift ? static_cast<char>(lower - 'a' + 'A') : lower, kTerminalModAlt);
        }
        if (ctrl) {
            if (key >= ImGuiKey_0 && key < ImGuiKey_0 + kDigitCount) {
                return TextStroke(static_cast<char>('0' + (key - ImGuiKey_0)), kTerminalModCtrl | prefix);
            }
            for (const CharacterKey& character : kCtrlCharacters) {
                if (character.imguiKey == key) {
                    return TextStroke(character.text, kTerminalModCtrl | prefix);
                }
            }
            return std::nullopt;
        }
        if (key >= ImGuiKey_0 && key < ImGuiKey_0 + kDigitCount && !shift) {
            return TextStroke(static_cast<char>('0' + (key - ImGuiKey_0)), kTerminalModAlt);
        }
        if (key == ImGuiKey_Space) {
            return TextStroke(' ', kTerminalModAlt);
        }
        return std::nullopt;
    }

    Optional<FixedString<kTerminalEncodedStrokeBytes>> EncodeTerminalStroke(const TerminalKeyStroke& stroke, TerminalInputPlatform platform, bool bracketedPaste) {
        if (platform != TerminalInputPlatform::Windows) {
            return std::nullopt;
        }
        const bool ctrl = (stroke.modifiers & kTerminalModCtrl) != 0;
        const bool alt = (stroke.modifiers & kTerminalModAlt) != 0;
        const bool shift = (stroke.modifiers & kTerminalModShift) != 0;
        // A lone ESC, also the one of Ctrl + `[`, and ESC DEL: the console holds such bytes back once it has read a sequence of its own
        const bool escape = stroke.isText ? stroke.text == kEscapeCharacter : stroke.key == TerminalKey::Escape;
        const bool altBackspace = !stroke.isText && stroke.key == TerminalKey::Backspace && alt;
        Optional<ConsoleKey> key;
        if ((escape || altBackspace) && !ctrl && !shift) {
            key = ConsoleNamedKey(escape ? TerminalKey::Escape : TerminalKey::Backspace, false);
        } else if (bracketedPaste) {
            return std::nullopt;
        } else if (!stroke.isText) {
            if (ctrl || shift) {
                key = ConsoleNamedKey(stroke.key, ctrl);
            }
        } else if (const bool letter = (stroke.text >= 'a' && stroke.text <= 'z') || (stroke.text >= 'A' && stroke.text <= 'Z'); ctrl ? !letter : alt) {
            key = ConsoleCharacterKey(stroke.text, ctrl);
        }
        if (!key) {
            return std::nullopt;
        }
        unsigned state = 0;
        state |= shift || key->shift ? kConsoleShift : 0U;
        state |= alt ? kConsoleLeftAlt : 0U;
        state |= ctrl ? kConsoleLeftCtrl : 0U;
        // The console keeps Ctrl + Escape and Alt + Escape for the system: a program gets the plain Escape
        if (key->virtualKey == kVirtualKeyEscape) {
            state &= kConsoleShift;
        }
        FixedString<kTerminalEncodedStrokeBytes> bytes;
        for (const int down : {1, 0}) {
            const auto sequence = Format("\x1b[{};0;{};{};{};1_", key->virtualKey, key->character, down, state);
            bytes.append(sequence.begin(), sequence.end());
        }
        return bytes;
    }

    bool IsTerminalAltGrText(uint8_t modifiers, bool hasTypedCharacters, TerminalInputPlatform platform) {
        const uint8_t altGr = kTerminalModCtrl | kTerminalModAlt;
        return platform == TerminalInputPlatform::Windows && (modifiers & altGr) == altGr && hasTypedCharacters;
    }

}  // namespace BECore
