#include <Widgets/Terminal/TerminalKeyMap.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint8_t kNoMods = 0;

        TerminalKeyStroke Require(const Optional<TerminalKeyStroke>& stroke) {
            EXPECT_TRUE(stroke.has_value());
            return stroke.value_or(TerminalKeyStroke{});
        }

    }  // namespace

    TEST(TerminalKeyMapTest, NamedKeysMapWithTheirModifiers) {
        const TerminalKeyStroke arrow = Require(MapTerminalKey(ImGuiKey_UpArrow, kTerminalModShift | kTerminalModAlt));
        EXPECT_FALSE(arrow.isText);
        EXPECT_EQ(arrow.key, TerminalKey::Up);
        EXPECT_EQ(arrow.modifiers, kTerminalModShift | kTerminalModAlt);

        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Enter, kNoMods)).key, TerminalKey::Enter);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_KeypadEnter, kNoMods)).key, TerminalKey::Enter);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Tab, kTerminalModShift)).key, TerminalKey::Tab);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Backspace, kTerminalModAlt)).key, TerminalKey::Backspace);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Escape, kNoMods)).key, TerminalKey::Escape);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_PageDown, kNoMods)).key, TerminalKey::PageDown);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Delete, kNoMods)).key, TerminalKey::Delete);
    }

    TEST(TerminalKeyMapTest, EveryFunctionKeyHasItsOwnKey) {
        for (int i = 0; i < 12; ++i) {
            const TerminalKeyStroke stroke = Require(MapTerminalKey(static_cast<ImGuiKey>(ImGuiKey_F1 + i), kNoMods));
            EXPECT_EQ(static_cast<int>(stroke.key), static_cast<int>(TerminalKey::F1) + i) << "F" << i + 1;
        }
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_F13, kNoMods).has_value());
    }

    TEST(TerminalKeyMapTest, CtrlLetterIsAControlCharacterAndShiftIsDropped) {
        const TerminalKeyStroke interrupt = Require(MapTerminalKey(ImGuiKey_C, kTerminalModCtrl));
        EXPECT_TRUE(interrupt.isText);
        EXPECT_EQ(interrupt.text, 'c');
        EXPECT_EQ(interrupt.modifiers, kTerminalModCtrl);

        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_C, kTerminalModCtrl | kTerminalModShift)).modifiers, kTerminalModCtrl);
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Z, kTerminalModCtrl)).text, 'z');
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Space, kTerminalModCtrl)).text, ' ');
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Backslash, kTerminalModCtrl)).text, '\\');
    }

    TEST(TerminalKeyMapTest, CtrlIJAndMStayWithTheirOwnKeys) {
        // libvterm would send these three as CSI u
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_I, kTerminalModCtrl).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_J, kTerminalModCtrl).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_M, kTerminalModCtrl).has_value());
    }

    TEST(TerminalKeyMapTest, AltIsTheEscapePrefix) {
        const TerminalKeyStroke lower = Require(MapTerminalKey(ImGuiKey_B, kTerminalModAlt));
        EXPECT_TRUE(lower.isText);
        EXPECT_EQ(lower.text, 'b');
        EXPECT_EQ(lower.modifiers, kTerminalModAlt);

        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_B, kTerminalModAlt | kTerminalModShift)).text, 'B');
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_7, kTerminalModAlt)).text, '7');
        EXPECT_EQ(Require(MapTerminalKey(ImGuiKey_Space, kTerminalModAlt)).text, ' ');

        const TerminalKeyStroke both = Require(MapTerminalKey(ImGuiKey_F, kTerminalModAlt | kTerminalModCtrl));
        EXPECT_EQ(both.text, 'f');
        EXPECT_EQ(both.modifiers, kTerminalModAlt | kTerminalModCtrl);
    }

    TEST(TerminalKeyMapTest, TypedKeysAreLeftToTheCharacterQueue) {
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_A, kNoMods).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_A, kTerminalModShift).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_5, kNoMods).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_Space, kNoMods).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_Comma, kNoMods).has_value());
        // Alt + Shift + digit types a symbol, not the digit
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_1, kTerminalModAlt | kTerminalModShift).has_value());
    }

    TEST(TerminalKeyMapTest, KeysWithNoMeaningGiveNone) {
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_None, kNoMods).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_LeftCtrl, kTerminalModCtrl).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_CapsLock, kNoMods).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_GamepadStart, kNoMods).has_value());
        EXPECT_FALSE(MapTerminalKey(ImGuiKey_Comma, kTerminalModCtrl).has_value());
    }

    TEST(TerminalKeyMapTest, ModifiersFollowTheCmdAndControlSwapOfMacOs) {
        const TerminalImGuiMods controlKey{.ctrl = true};
        const TerminalImGuiMods cmdOnMac{.ctrl = true};
        const TerminalImGuiMods physicalControlOnMac{.super = true};

        EXPECT_EQ(GetTerminalModifiers(controlKey, false), kTerminalModCtrl);
        EXPECT_EQ(GetTerminalModifiers(physicalControlOnMac, true), kTerminalModCtrl);
        // Cmd on macOS is for the operating system and the editor, never a Control for the program
        EXPECT_EQ(GetTerminalModifiers(cmdOnMac, true), kNoMods);
        EXPECT_TRUE(HoldsTerminalCommandKey(cmdOnMac, true));
        EXPECT_FALSE(HoldsTerminalCommandKey(physicalControlOnMac, true));
        EXPECT_FALSE(HoldsTerminalCommandKey(controlKey, false));
        EXPECT_TRUE(HoldsTerminalCommandKey(TerminalImGuiMods{.super = true}, false));

        const TerminalImGuiMods all{.ctrl = true, .shift = true, .alt = true};
        EXPECT_EQ(GetTerminalModifiers(all, false), kTerminalModCtrl | kTerminalModShift | kTerminalModAlt);
    }

    TEST(TerminalKeyMapTest, PasteIsCmdVOnMacAndCtrlShiftVElsewhere) {
        EXPECT_TRUE(IsTerminalPasteChord(ImGuiKey_V, TerminalImGuiMods{.ctrl = true}, true));
        EXPECT_FALSE(IsTerminalPasteChord(ImGuiKey_V, TerminalImGuiMods{.super = true}, true));  // the Control key: 0x16 for the program
        EXPECT_FALSE(IsTerminalPasteChord(ImGuiKey_C, TerminalImGuiMods{.ctrl = true}, true));

        EXPECT_TRUE(IsTerminalPasteChord(ImGuiKey_V, TerminalImGuiMods{.ctrl = true, .shift = true}, false));
        EXPECT_FALSE(IsTerminalPasteChord(ImGuiKey_V, TerminalImGuiMods{.ctrl = true}, false));
        EXPECT_FALSE(IsTerminalPasteChord(ImGuiKey_V, TerminalImGuiMods{.shift = true}, false));
        EXPECT_FALSE(IsTerminalPasteChord(ImGuiKey_V, TerminalImGuiMods{.ctrl = true, .shift = true, .alt = true}, false));
    }

}  // namespace BECore::Tests
