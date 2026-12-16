#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Terminal/TerminalCompose.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kSmallCap = 8;

        bool Has(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    TEST(TerminalComposeTest, TrimCutsTrailingBlanksAndLineBreaksOnly) {
        EXPECT_EQ(TrimComposeText("fix it \t\r\n\n "), "fix it");
        EXPECT_EQ(TrimComposeText("  lead\nsecond  line\n"), "  lead\nsecond  line");
        EXPECT_EQ(TrimComposeText("one"), "one");
    }

    TEST(TerminalComposeTest, TrimOfOnlyBlanksOrNothingIsEmpty) {
        EXPECT_TRUE(TrimComposeText("").empty());
        EXPECT_TRUE(TrimComposeText(" \t\r\n ").empty());
    }

    TEST(TerminalComposeTest, TrimKeepsMultiByteCharactersWhole) {
        const StringView text = "Привет, мир\n";
        EXPECT_EQ(TrimComposeText(text), "Привет, мир");
    }

    TEST(TerminalComposeTest, InsertIntoAnEmptyFieldAddsNoSeparator) {
        String text;
        EXPECT_EQ(InsertIntoCompose(text, "Root/Ball"), ComposeInsert::Inserted);
        EXPECT_EQ(text, "Root/Ball");
    }

    TEST(TerminalComposeTest, InsertAfterTextAddsOneSpace) {
        String text = "look at";
        EXPECT_EQ(InsertIntoCompose(text, "Root/Ball"), ComposeInsert::Inserted);
        EXPECT_EQ(text, "look at Root/Ball");
    }

    TEST(TerminalComposeTest, NoSeparatorAfterABlankOrALineBreak) {
        for (const StringView end : {" ", "\t", "\n", "\r\n"}) {
            String text = String("see") + String(end);
            EXPECT_EQ(InsertIntoCompose(text, "a"), ComposeInsert::Inserted);
            EXPECT_EQ(text, String("see") + String(end) + "a");
        }
    }

    TEST(TerminalComposeTest, InsertExactlyAtTheCapIsInsertedAndOneByteMoreIsTooLong) {
        String atCap = "abc";
        EXPECT_EQ(InsertIntoCompose(atCap, "defg", kSmallCap), ComposeInsert::Inserted);
        EXPECT_EQ(atCap.size(), kSmallCap) << "three bytes, a space and four";

        String pastCap = "abc";
        EXPECT_EQ(InsertIntoCompose(pastCap, "defgh", kSmallCap), ComposeInsert::TooLong);
        EXPECT_EQ(pastCap, "abc");

        String noSeparator = "abc ";
        EXPECT_EQ(InsertIntoCompose(noSeparator, "defg", kSmallCap), ComposeInsert::Inserted);
        EXPECT_EQ(noSeparator.size(), kSmallCap);
    }

    TEST(TerminalComposeTest, TheDefaultCapIsTheFieldsAndAnEmptyPieceChangesNothing) {
        String text(kTerminalComposeMaxBytes, 'a');
        EXPECT_EQ(InsertIntoCompose(text, ""), ComposeInsert::Inserted);
        EXPECT_EQ(text.size(), kTerminalComposeMaxBytes);
        EXPECT_EQ(InsertIntoCompose(text, "b"), ComposeInsert::TooLong);
        EXPECT_EQ(text.size(), kTerminalComposeMaxBytes);
    }

    TEST(TerminalComposeTest, AMultiByteStringIsAppendedWholeOrNotAtAll) {
        String text;
        EXPECT_EQ(InsertIntoCompose(text, "Игра/Мяч", kSmallCap), ComposeInsert::TooLong) << "eight characters are fifteen bytes";
        EXPECT_TRUE(text.empty());
        EXPECT_EQ(InsertIntoCompose(text, "Мяч", kSmallCap), ComposeInsert::Inserted);
        EXPECT_EQ(text, "Мяч");
    }

    TEST(TerminalComposeTest, TheContextHasTheSelectionAndNoLogAndStaysWithinTheCap) {
        TodoContextInput input;
        input.node = "Root/Ball";
        input.asset = "config/Thing.xml";
        input.scene = "Main";
        input.log = {"12:00:00 WARNING Core: something odd", "12:00:01 ERROR Core: worse"};

        const String context = BuildComposeContext(input, kTerminalComposeMaxBytes);

        EXPECT_TRUE(Has(context, "\"node\":\"Root/Ball\""));
        EXPECT_TRUE(Has(context, "\"asset\":\"config/Thing.xml\""));
        EXPECT_TRUE(Has(context, "\"scene\":\"Main\""));
        EXPECT_FALSE(Has(context, "\"log\"")) << context.c_str();
        EXPECT_LE(context.size(), kTerminalComposeMaxBytes);

        input.log.clear();
        EXPECT_EQ(context, BuildTodoContext(input, kTerminalComposeMaxBytes)) << "the same keys and order as editor_context";
    }

    TEST(TerminalComposeTest, TheFourTerminalCommandsAreRowsOfTheTable) {
        const Vector<PoolString> ids = {EditorCommandIds::kTerminalSend, EditorCommandIds::kTerminalInsertNode, EditorCommandIds::kTerminalInsertAsset, EditorCommandIds::kTerminalInsertContext};
        for (const PoolString id : ids) {
            const EditorCommand* command = FindEditorCommand(id);
            ASSERT_NE(command, nullptr) << id.ToStringView().data();
            EXPECT_FALSE(command->rebindable);
            EXPECT_FALSE(command->defaultChord.has_value());
        }
    }

}  // namespace BECore::Tests
