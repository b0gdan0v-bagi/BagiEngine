#include <Common/EditorCommandRecorder.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(EditorCommandArgumentTest, EmitWithArgumentReachesSubscriber) {
        EditorCommandRecorder recorder;
        EditorCommandEvent::Emit("fileChanges.apply"_intern, String("assets/a.png"));
        ASSERT_EQ(recorder.recorded.size(), 1u);
        EXPECT_EQ(recorder.recorded[0].commandId, "fileChanges.apply"_intern);
        EXPECT_EQ(recorder.recorded[0].argument, "assets/a.png");
    }

    TEST(EditorCommandArgumentTest, EmitWithoutArgumentGivesEmptyOne) {
        EditorCommandRecorder recorder;
        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        ASSERT_EQ(recorder.recorded.size(), 1u);
        EXPECT_EQ(recorder.recorded[0].commandId, EditorCommandIds::kViewConsole);
        EXPECT_TRUE(recorder.recorded[0].argument.empty());
    }

    TEST(EditorCommandArgumentTest, TableCommandIsStillFound) {
        const EditorCommand* command = FindEditorCommand(EditorCommandIds::kViewConsole);
        ASSERT_NE(command, nullptr);
        EXPECT_EQ(command->id, EditorCommandIds::kViewConsole);
    }

}  // namespace BECore::Tests
