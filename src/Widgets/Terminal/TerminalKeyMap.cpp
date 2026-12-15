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

        constexpr int kLetterCount = ImGuiKey_Z - ImGuiKey_A + 1;
        constexpr int kDigitCount = ImGuiKey_9 - ImGuiKey_0 + 1;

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
        if (key >= ImGuiKey_A && key < ImGuiKey_A + kLetterCount) {
            const char lower = static_cast<char>('a' + (key - ImGuiKey_A));
            if (ctrl) {
                // libvterm sends Ctrl + I, J and M as CSI u, which a shell does not read; Tab and Enter have keys of their own
                const bool needsCsiU = lower == 'i' || lower == 'j' || lower == 'm';
                return needsCsiU ? Optional<TerminalKeyStroke>{} : Optional<TerminalKeyStroke>{TextStroke(lower, kTerminalModCtrl | prefix)};
            }
            return TextStroke(shift ? static_cast<char>(lower - 'a' + 'A') : lower, kTerminalModAlt);
        }
        if (ctrl) {
            if (key == ImGuiKey_Space) {
                return TextStroke(' ', kTerminalModCtrl | prefix);
            }
            if (key == ImGuiKey_Backslash) {
                return TextStroke('\\', kTerminalModCtrl | prefix);
            }
            if (key == ImGuiKey_RightBracket) {
                return TextStroke(']', kTerminalModCtrl | prefix);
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
