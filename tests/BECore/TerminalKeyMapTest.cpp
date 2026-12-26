#include <Widgets/Terminal/TerminalKeyMap.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint8_t kNoMods = 0;

        TerminalKeyStroke Require(const Optional<TerminalKeyStroke>& stroke) {
            EXPECT_TRUE(stroke.has_value());
            return stroke.value_or(TerminalKeyStroke{});
        }

        TerminalKeyStroke KeyStroke(TerminalKey key, uint8_t modifiers) {
            return {.key = key, .modifiers = modifiers};
        }

        TerminalKeyStroke CharacterStroke(char text, uint8_t modifiers) {
            return {.isText = true, .text = text, .modifiers = modifiers};
        }

        /// The press of the console's input sequence `vk;scan;char;down;state;repeat`, without its release; empty when nothing is encoded
        String Press(const TerminalKeyStroke& stroke, bool bracketedPaste = false, TerminalInputPlatform platform = TerminalInputPlatform::Windows) {
            const auto bytes = EncodeTerminalStroke(stroke, platform, bracketedPaste);
            if (!bytes) {
                return {};
            }
            const String all(bytes->data(), bytes->size());
            return all.substr(0, all.find('_') + 1);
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

    TEST(TerminalKeyMapTest, EveryCtrlAndAltChordOfOpenCodeReachesTheProgram) {
        constexpr uint8_t kShift = kTerminalModShift;
        constexpr uint8_t kAlt = kTerminalModAlt;
        constexpr uint8_t kCtrl = kTerminalModCtrl;
        struct Chord {
            ImGuiKey key;
            uint8_t modifiers;
            StringView bytes;
        };
        // The explicit length keeps the NUL of Ctrl + Space
        const Chord chords[] = {
            {ImGuiKey_A, kCtrl, "\x01"},
            {ImGuiKey_B, kCtrl, "\x02"},
            {ImGuiKey_C, kCtrl, "\x03"},
            {ImGuiKey_D, kCtrl, "\x04"},
            {ImGuiKey_E, kCtrl, "\x05"},
            {ImGuiKey_F, kCtrl, "\x06"},
            {ImGuiKey_G, kCtrl, "\x07"},
            {ImGuiKey_I, kCtrl, "\x09"},
            {ImGuiKey_J, kCtrl, "\x0a"},
            {ImGuiKey_K, kCtrl, "\x0b"},
            {ImGuiKey_L, kCtrl, "\x0c"},
            {ImGuiKey_M, kCtrl, "\x0d"},
            {ImGuiKey_N, kCtrl, "\x0e"},
            {ImGuiKey_O, kCtrl, "\x0f"},
            {ImGuiKey_P, kCtrl, "\x10"},
            {ImGuiKey_R, kCtrl, "\x12"},
            {ImGuiKey_T, kCtrl, "\x14"},
            {ImGuiKey_U, kCtrl, "\x15"},
            {ImGuiKey_V, kCtrl, "\x16"},
            {ImGuiKey_W, kCtrl, "\x17"},
            {ImGuiKey_X, kCtrl, "\x18"},
            {ImGuiKey_Z, kCtrl, "\x1a"},
            {ImGuiKey_Space, kCtrl, StringView("\0", 1)},
            {ImGuiKey_Minus, kCtrl, "\x1f"},
            {ImGuiKey_Period, kCtrl, "\x1b[46;5u"},
            {ImGuiKey_LeftBracket, kCtrl, "\x1b"},
            {ImGuiKey_RightBracket, kCtrl, "\x1d"},
            {ImGuiKey_Backslash, kCtrl, "\x1c"},
            {ImGuiKey_Slash, kCtrl, "\x1f"},
            {ImGuiKey_0, kCtrl, "\x1b[48;5u"},
            {ImGuiKey_1, kCtrl, "\x1b[49;5u"},
            {ImGuiKey_2, kCtrl, "\x1b[50;5u"},
            {ImGuiKey_3, kCtrl, "\x1b[51;5u"},
            {ImGuiKey_4, kCtrl, "\x1b[52;5u"},
            {ImGuiKey_5, kCtrl, "\x1b[53;5u"},
            {ImGuiKey_6, kCtrl, "\x1b[54;5u"},
            {ImGuiKey_7, kCtrl, "\x1b[55;5u"},
            {ImGuiKey_8, kCtrl, "\x1b[56;5u"},
            {ImGuiKey_9, kCtrl, "\x1b[57;5u"},
            {ImGuiKey_Tab, kCtrl, "\x1b[9;5u"},
            {ImGuiKey_Enter, kCtrl, "\x1b[13;5u"},
            {ImGuiKey_Backspace, kCtrl, "\x1b[127;5u"},
            {ImGuiKey_Delete, kCtrl, "\x1b[3;5~"},
            {ImGuiKey_LeftArrow, kCtrl, "\x1b[1;5D"},
            {ImGuiKey_RightArrow, kCtrl, "\x1b[1;5C"},

            // A legacy terminal cannot tell Ctrl + Shift + a letter from Ctrl + the letter
            {ImGuiKey_A, kCtrl | kShift, "\x01"},
            {ImGuiKey_D, kCtrl | kShift, "\x04"},
            {ImGuiKey_E, kCtrl | kShift, "\x05"},
            {ImGuiKey_P, kCtrl | kShift, "\x10"},
            {ImGuiKey_T, kCtrl | kShift, "\x14"},
            {ImGuiKey_Tab, kCtrl | kShift, "\x1b[1;6Z"},

            {ImGuiKey_A, kAlt,
             "\x1b"
             "a"},
            {ImGuiKey_B, kAlt,
             "\x1b"
             "b"},
            {ImGuiKey_D, kAlt,
             "\x1b"
             "d"},
            {ImGuiKey_E, kAlt,
             "\x1b"
             "e"},
            {ImGuiKey_F, kAlt,
             "\x1b"
             "f"},
            {ImGuiKey_A, kAlt | kShift,
             "\x1b"
             "A"},
            {ImGuiKey_B, kAlt | kShift,
             "\x1b"
             "B"},
            {ImGuiKey_E, kAlt | kShift,
             "\x1b"
             "E"},
            {ImGuiKey_F, kAlt | kShift,
             "\x1b"
             "F"},
            {ImGuiKey_LeftArrow, kAlt, "\x1b[1;3D"},
            {ImGuiKey_RightArrow, kAlt, "\x1b[1;3C"},
            {ImGuiKey_UpArrow, kAlt, "\x1b[1;3A"},
            {ImGuiKey_DownArrow, kAlt, "\x1b[1;3B"},
            {ImGuiKey_LeftArrow, kAlt | kShift, "\x1b[1;4D"},
            {ImGuiKey_RightArrow, kAlt | kShift, "\x1b[1;4C"},
            {ImGuiKey_UpArrow, kAlt | kShift, "\x1b[1;4A"},
            {ImGuiKey_DownArrow, kAlt | kShift, "\x1b[1;4B"},
            {ImGuiKey_Home, kAlt, "\x1b[1;3H"},
            {ImGuiKey_End, kAlt, "\x1b[1;3F"},
            {ImGuiKey_Enter, kAlt, "\x1b\r"},
            {ImGuiKey_Backspace, kAlt, "\x1b\x7f"},
            {ImGuiKey_Delete, kAlt, "\x1b[3;3~"},

            {ImGuiKey_B, kCtrl | kAlt, "\x1b\x02"},
            {ImGuiKey_D, kCtrl | kAlt, "\x1b\x04"},
            {ImGuiKey_E, kCtrl | kAlt, "\x1b\x05"},
            {ImGuiKey_F, kCtrl | kAlt, "\x1b\x06"},
            {ImGuiKey_G, kCtrl | kAlt, "\x1b\x07"},
            {ImGuiKey_K, kCtrl | kAlt, "\x1b\x0b"},
            {ImGuiKey_N, kCtrl | kAlt, "\x1b\x0e"},
            {ImGuiKey_P, kCtrl | kAlt, "\x1b\x10"},
            {ImGuiKey_U, kCtrl | kAlt, "\x1b\x15"},
            {ImGuiKey_Y, kCtrl | kAlt, "\x1b\x19"},
            {ImGuiKey_LeftBracket, kCtrl | kAlt, "\x1b[91;7u"},
            {ImGuiKey_RightBracket, kCtrl | kAlt, "\x1b\x1d"},
            {ImGuiKey_UpArrow, kCtrl | kAlt, "\x1b[1;7A"},
            {ImGuiKey_DownArrow, kCtrl | kAlt, "\x1b[1;7B"},
            {ImGuiKey_LeftArrow, kCtrl | kAlt, "\x1b[1;7D"},
            {ImGuiKey_RightArrow, kCtrl | kAlt, "\x1b[1;7C"},
            {ImGuiKey_PageUp, kCtrl | kAlt, "\x1b[5;7~"},
            {ImGuiKey_PageDown, kCtrl | kAlt, "\x1b[6;7~"},
            {ImGuiKey_Home, kCtrl | kAlt, "\x1b[1;7H"},
            {ImGuiKey_End, kCtrl | kAlt, "\x1b[1;7F"},

            {ImGuiKey_Enter, kShift, "\x1b[13;2u"},
            {ImGuiKey_Tab, kShift, "\x1b[Z"},
            {ImGuiKey_F2, kNoMods, "\x1bOQ"},
            {ImGuiKey_F2, kShift, "\x1b[1;2Q"},
        };

        TerminalScreen screen(4, 20, 0);
        String sent;
        screen.SetOutputHandler([&sent](StringView bytes) { sent.append(bytes.data(), bytes.size()); });
        for (const Chord& chord : chords) {
            SCOPED_TRACE(::testing::Message() << ImGui::GetKeyName(chord.key) << " with modifiers " << static_cast<int>(chord.modifiers));
            const Optional<TerminalKeyStroke> stroke = MapTerminalKey(chord.key, chord.modifiers);
            ASSERT_TRUE(stroke.has_value());
            sent.clear();
            if (stroke->isText) {
                screen.SendText(StringView(&stroke->text, 1), stroke->modifiers);
            } else {
                screen.SendKey(stroke->key, stroke->modifiers);
            }
            EXPECT_EQ(StringView(sent), chord.bytes);
        }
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

    TEST(TerminalKeyMapTest, TheWindowsConsoleIsToldTheKeyOfAStrokeItCannotReadFromXtermBytes) {
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Enter, kTerminalModShift)), "\x1b[13;0;13;1;16;1_");
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Backspace, kTerminalModCtrl)), "\x1b[8;0;127;1;8;1_");
        EXPECT_EQ(Press(CharacterStroke(' ', kTerminalModCtrl)), "\x1b[32;0;32;1;8;1_");
        EXPECT_EQ(Press(CharacterStroke('1', kTerminalModCtrl)), "\x1b[49;0;0;1;8;1_");
        // Alt + a character is named too, so the keyboard layout of the console does not choose the key
        EXPECT_EQ(Press(CharacterStroke('X', kTerminalModAlt)), "\x1b[88;0;88;1;18;1_");
        // The system keeps Ctrl + Escape, so the program gets the plain key
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Escape, kTerminalModCtrl)), "\x1b[27;0;27;1;0;1_");

        // What the console reads as it is
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Enter, kNoMods)), "");
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Enter, kTerminalModAlt)), "");
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Up, kTerminalModCtrl)), "");
        EXPECT_EQ(Press(CharacterStroke('c', kTerminalModCtrl)), "");

        const auto both = EncodeTerminalStroke(KeyStroke(TerminalKey::Tab, kTerminalModCtrl), TerminalInputPlatform::Windows, false);
        ASSERT_TRUE(both.has_value());
        EXPECT_EQ(String(both->data(), both->size()), "\x1b[9;0;9;1;8;1_\x1b[9;0;9;0;8;1_") << "a key goes down and comes up";
    }

    TEST(TerminalKeyMapTest, AProgramThatAskedForBracketedPasteIsGivenTheXtermBytesBesidesTheLoneEscapes) {
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Enter, kTerminalModShift), true), "");
        EXPECT_EQ(Press(CharacterStroke('x', kTerminalModAlt), true), "");
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Escape, kTerminalModShift), true), "");

        // The console holds these back once it has read a sequence of its own, whatever the program reads
        EXPECT_NE(Press(KeyStroke(TerminalKey::Escape, kNoMods), true), "");
        EXPECT_NE(Press(CharacterStroke('\x1b', kNoMods), true), "");
        EXPECT_NE(Press(KeyStroke(TerminalKey::Backspace, kTerminalModAlt), true), "");
    }

    TEST(TerminalKeyMapTest, NothingIsEncodedForATty) {
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Enter, kTerminalModShift), false, TerminalInputPlatform::Posix), "");
        EXPECT_EQ(Press(KeyStroke(TerminalKey::Escape, kNoMods), false, TerminalInputPlatform::Posix), "");
        EXPECT_EQ(Press(CharacterStroke('x', kTerminalModAlt), false, TerminalInputPlatform::Posix), "");
    }

    TEST(TerminalKeyMapTest, CtrlAndAltThatTypedCharactersAreAltGrOnWindows) {
        constexpr uint8_t kAltGr = kTerminalModCtrl | kTerminalModAlt;
        EXPECT_TRUE(IsTerminalAltGrText(kAltGr, true, TerminalInputPlatform::Windows));
        EXPECT_FALSE(IsTerminalAltGrText(kAltGr, false, TerminalInputPlatform::Windows));
        EXPECT_FALSE(IsTerminalAltGrText(kTerminalModAlt, true, TerminalInputPlatform::Windows));
        EXPECT_FALSE(IsTerminalAltGrText(kTerminalModCtrl, true, TerminalInputPlatform::Windows));
        EXPECT_FALSE(IsTerminalAltGrText(kAltGr, true, TerminalInputPlatform::Posix));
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
