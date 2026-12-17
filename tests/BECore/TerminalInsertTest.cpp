#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Terminal/TerminalInsert.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        bool Has(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    TEST(TerminalInsertTest, TheContextHasTheSelectionAndNoLogAndStaysWithinTheCap) {
        TodoContextInput input;
        input.node = "Root/Ball";
        input.asset = "config/Thing.xml";
        input.scene = "Main";
        input.log = {"12:00:00 WARNING Core: something odd", "12:00:01 ERROR Core: worse"};

        const String context = BuildInsertContext(input, kTerminalInsertContextMaxBytes);

        EXPECT_TRUE(Has(context, "\"node\":\"Root/Ball\""));
        EXPECT_TRUE(Has(context, "\"asset\":\"config/Thing.xml\""));
        EXPECT_TRUE(Has(context, "\"scene\":\"Main\""));
        EXPECT_FALSE(Has(context, "\"log\"")) << context.c_str();
        EXPECT_LE(context.size(), kTerminalInsertContextMaxBytes);

        input.log.clear();
        EXPECT_EQ(context, BuildTodoContext(input, kTerminalInsertContextMaxBytes)) << "the same keys and order as editor_context";
    }

    TEST(TerminalInsertTest, TheThreeInsertCommandsAreRowsOfTheTable) {
        const Vector<PoolString> ids = {EditorCommandIds::kTerminalInsertNode, EditorCommandIds::kTerminalInsertAsset, EditorCommandIds::kTerminalInsertContext};
        for (const PoolString id : ids) {
            const EditorCommand* command = FindEditorCommand(id);
            ASSERT_NE(command, nullptr) << id.ToStringView().data();
            EXPECT_FALSE(command->rebindable);
            EXPECT_FALSE(command->defaultChord.has_value());
        }
    }

}  // namespace BECore::Tests
