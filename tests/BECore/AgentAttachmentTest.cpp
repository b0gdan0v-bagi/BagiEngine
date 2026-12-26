#include <Common/Printers.h>
#include <Widgets/Terminal/AgentAttachment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        TerminalKeyStroke Key(TerminalKey key, uint8_t modifiers = 0) {
            TerminalKeyStroke stroke;
            stroke.key = key;
            stroke.modifiers = modifiers;
            return stroke;
        }

        TerminalKeyStroke Chord(char text, uint8_t modifiers) {
            TerminalKeyStroke stroke;
            stroke.isText = true;
            stroke.text = text;
            stroke.modifiers = modifiers;
            return stroke;
        }

        /// What an Enter with no modifier sends before itself
        String Enter(AgentAttachment& attachment) {
            return String(attachment.NoteStroke(Key(TerminalKey::Enter)));
        }

        String Typed(AgentAttachment& attachment, StringView text) {
            attachment.NoteTyped(text);
            return Enter(attachment);
        }

    }  // namespace

    TEST(AgentAttachmentTest, AnEnterAfterATypedMessageSendsTheChosenPathAndALoneOneSendsNothing) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");

        EXPECT_EQ(Enter(attachment), "");
        EXPECT_EQ(Typed(attachment, "make it bigger"), " Canvas/Button");
        EXPECT_EQ(Enter(attachment), "") << "the message was sent: counting starts again";
    }

    TEST(AgentAttachmentTest, AOneKeyAnswerToAMenuSendsNothing) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");

        EXPECT_EQ(Typed(attachment, "1"), "");
        EXPECT_EQ(Typed(attachment, "y"), "");
        EXPECT_EQ(Typed(attachment, "  "), "") << "spaces tick a menu's boxes";
    }

    TEST(AgentAttachmentTest, AnEnterWithAModifierSendsNothingAndKeepsTheCount) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");
        attachment.NoteTyped("first line");

        for (const uint8_t modifiers : {kTerminalModShift, kTerminalModAlt, kTerminalModCtrl}) {
            EXPECT_EQ(attachment.NoteStroke(Key(TerminalKey::Enter, modifiers)), "");
        }
        EXPECT_EQ(Enter(attachment), " Canvas/Button");
    }

    TEST(AgentAttachmentTest, EscAndCtrlCDropWhatWasTypedAndBackspaceTakesOneBack) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");

        attachment.NoteTyped("hello");
        EXPECT_EQ(attachment.NoteStroke(Key(TerminalKey::Escape)), "");
        EXPECT_EQ(Enter(attachment), "");

        attachment.NoteTyped("hello");
        EXPECT_EQ(attachment.NoteStroke(Chord('c', kTerminalModCtrl)), "");
        EXPECT_EQ(Enter(attachment), "");

        attachment.NoteTyped("ab");
        EXPECT_EQ(attachment.NoteStroke(Key(TerminalKey::Backspace)), "");
        EXPECT_EQ(Enter(attachment), "") << "one character is left";
    }

    TEST(AgentAttachmentTest, AChordThatErasesMoreThanACharacterStartsTheCountAgain) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");
        const TerminalKeyStroke chords[] = {Chord('u', kTerminalModCtrl), Chord('w', kTerminalModCtrl), Chord('k', kTerminalModCtrl), Key(TerminalKey::Backspace, kTerminalModCtrl),
                                            Key(TerminalKey::Backspace, kTerminalModAlt)};

        for (const TerminalKeyStroke& chord : chords) {
            attachment.NoteTyped("hello");
            EXPECT_EQ(attachment.NoteStroke(chord), "");
            EXPECT_EQ(Enter(attachment), "");

            attachment.NoteTyped("hello");
            EXPECT_EQ(attachment.NoteStroke(chord), "");
            EXPECT_EQ(Typed(attachment, "a new one"), " Canvas/Button");

            // The command may still stand in front of what was erased
            attachment.NoteTyped("/model x");
            EXPECT_EQ(attachment.NoteStroke(chord), "");
            attachment.NoteTyped("o");
            EXPECT_EQ(attachment.NoteStroke(Key(TerminalKey::Backspace)), "");
            EXPECT_EQ(Typed(attachment, "opus"), "");

            attachment.NoteTyped("hello");
            EXPECT_EQ(attachment.NoteStroke(chord), "");
            EXPECT_EQ(Typed(attachment, "/clear"), "") << "a command typed over what was erased";
        }
    }

    TEST(AgentAttachmentTest, ACommandOfTheProgramGetsNoPath) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/x; rm -rf");

        for (const StringView command : {"/clear", "!ls", "# remember this", "  /model"}) {
            EXPECT_EQ(Typed(attachment, command), "") << String(command).c_str();
        }
        EXPECT_EQ(Typed(attachment, "what is in a/b"), " Canvas/x; rm -rf") << "a slash inside a message is no command";
    }

    TEST(AgentAttachmentTest, AnEnterThatDoesNotSendTheMessageWaitsForTheOneThatDoes) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");

        attachment.NoteTyped("first \\");
        EXPECT_EQ(Enter(attachment), "") << "a new line";
        EXPECT_EQ(Typed(attachment, "second"), " Canvas/Button");

        attachment.NoteTyped("look at @Con");
        EXPECT_EQ(Enter(attachment), "") << "takes the completion";
        EXPECT_EQ(Enter(attachment), " Canvas/Button");
    }

    TEST(AgentAttachmentTest, TheLastChoiceGoesAndADetachHoldsUntilAnother) {
        AgentAttachment attachment;
        EXPECT_EQ(Typed(attachment, "hello"), "") << "nothing is chosen";

        attachment.ChooseNode("Canvas/Button");
        attachment.ChooseFile("assets/sprites/gem.png");
        EXPECT_EQ(attachment.GetPath(), "assets/sprites/gem.png");

        attachment.Detach();
        EXPECT_EQ(attachment.GetPath(), "");
        attachment.ChooseFile("assets/sprites/gem.png");
        attachment.MoveNode("Canvas/Panel/Button");
        EXPECT_EQ(attachment.GetPath(), "") << "neither is a new choice";
        EXPECT_EQ(Typed(attachment, "hello"), "");

        attachment.ChooseNode("Canvas/Title");
        EXPECT_EQ(Typed(attachment, "hello"), " Canvas/Title");
    }

    TEST(AgentAttachmentTest, ANodeThatMovedKeepsItsPlaceAndAClearedSelectionLeavesAFile) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");
        attachment.MoveNode("Canvas/Panel/Button");
        EXPECT_EQ(attachment.GetPath(), "Canvas/Panel/Button");

        attachment.ChooseNode("");
        EXPECT_EQ(attachment.GetPath(), "");

        attachment.ChooseFile("assets/a.png");
        attachment.ChooseNode("");
        EXPECT_EQ(attachment.GetPath(), "assets/a.png");
        attachment.ChooseFile("");
        EXPECT_EQ(attachment.GetPath(), "");
    }

    TEST(AgentAttachmentTest, ANameCannotPutAControlCharacterOrANewLineIntoTheProgram) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/a\x1b[201~\r\nrm\tb\x7f\xc2\x9b\xe2\x80\xa8"
                              "c");

        const String mention = Typed(attachment, "hello");
        EXPECT_EQ(mention, " Canvas/a [201~  rm b   c");
    }

}  // namespace BECore::Tests
