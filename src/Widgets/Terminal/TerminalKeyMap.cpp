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

}  // namespace BECore
