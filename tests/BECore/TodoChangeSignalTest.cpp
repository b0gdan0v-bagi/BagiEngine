#include <BECore/File/File.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Todo/TodoChangeSignal.h>
#include <chrono>

namespace BECore::Tests {

    namespace {

        class TodoChangeSignalTest : public ::testing::Test {
        protected:
            Path File() const {
                return Path(_folder.PathOf("changed.json"));
            }

            void Touch(int seconds) {
                WriteFile(File(), "{}");
                SetWriteTime(File(), std::chrono::seconds(seconds));
            }

            TestTempFolder _folder{"BagiTodoChangeSignalTest"};
            TodoChangeSignal _signal;
        };

        Path Resolve(const HashMap<String, String>& variables) {
            return ResolveTodoChangedPath([&](StringView name) -> StringView {
                const auto found = variables.find(String(name));
                return found == variables.end() ? StringView() : StringView(found->second);
            });
        }

    }  // namespace

    TEST_F(TodoChangeSignalTest, TheFirstLookOnlyRecordsAndAnUntouchedFileIsNoChange) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        _signal.SetPath(File());

        EXPECT_FALSE(_signal.Check(0.0));
        EXPECT_FALSE(_signal.Check(10.0));
        EXPECT_FALSE(_signal.Check(20.0));
    }

    TEST_F(TodoChangeSignalTest, ATouchedFileIsOneChange) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(0.0));

        ASSERT_NO_FATAL_FAILURE(Touch(-50));
        EXPECT_TRUE(_signal.Check(10.0));
        EXPECT_FALSE(_signal.Check(20.0)) << "told once";
    }

    TEST_F(TodoChangeSignalTest, AMissingFileIsNoChangeAndOneThatAppearsLaterIs) {
        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(0.0));
        EXPECT_FALSE(_signal.Check(10.0));

        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        EXPECT_TRUE(_signal.Check(20.0));
        EXPECT_FALSE(_signal.Check(30.0));
    }

    TEST_F(TodoChangeSignalTest, ADeletedAndMadeAgainFileIsAChange) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(0.0));

        ASSERT_TRUE(RemoveFile(File().View()).has_value());
        EXPECT_FALSE(_signal.Check(10.0)) << "gone is no change";

        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        EXPECT_TRUE(_signal.Check(20.0)) << "back, even with a time as old as before";
    }

    TEST_F(TodoChangeSignalTest, TheFileIsLookedAtOncePerGate) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(100.0));

        ASSERT_NO_FATAL_FAILURE(Touch(-50));
        EXPECT_FALSE(_signal.Check(100.0 + kTodoSignalCheckSeconds - 0.1)) << "too soon: no look, so no change yet";
        EXPECT_TRUE(_signal.Check(100.0 + kTodoSignalCheckSeconds));
    }

    TEST_F(TodoChangeSignalTest, ANewPathStartsOverAndAnEmptyOneNeverSignals) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(0.0));

        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(0.0)) << "the first look of the new path only records";

        _signal.SetPath({});
        EXPECT_FALSE(_signal.Check(100.0));
    }

    TEST_F(TodoChangeSignalTest, ALookInASettledFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        _signal.SetPath(File());
        EXPECT_FALSE(_signal.Check(0.0));
        double now = 10.0;
        ExpectNoAllocations([&] {
            for (int i = 0; i < 3; ++i) {
                EXPECT_FALSE(_signal.Check(now));
                now += kTodoSignalCheckSeconds;
            }
        });
    }

    TEST(TodoChangeSignalPathTest, TheVariableNamesTheFileAndATildeIsTheHome) {
        HashMap<String, String> variables;
        EXPECT_TRUE(Resolve(variables).Empty());

        variables["HOME"] = "/home/person";
        EXPECT_EQ(Resolve(variables), Path("/home/person/.claude/todo/changed.json"));

        variables["TODO_CHANGED_FILE"] = "~/signals/changed.json";
        EXPECT_EQ(Resolve(variables), Path("/home/person/signals/changed.json"));

        variables["TODO_CHANGED_FILE"] = "/var/signal.json";
        EXPECT_EQ(Resolve(variables), Path("/var/signal.json"));
    }

    TEST(TodoChangeSignalPathTest, TheWindowsProfileIsTheHomeOnWindowsOnly) {
        HashMap<String, String> variables;
        variables["USERPROFILE"] = "C:/Users/person";
#ifdef _WIN32
        EXPECT_EQ(Resolve(variables), Path("C:/Users/person/.claude/todo/changed.json"));

        variables["HOME"] = "/home/person";
        EXPECT_EQ(Resolve(variables), Path("C:/Users/person/.claude/todo/changed.json"));
#else
        EXPECT_TRUE(Resolve(variables).Empty());

        variables["HOME"] = "/home/person";
        EXPECT_EQ(Resolve(variables), Path("/home/person/.claude/todo/changed.json"));
#endif
    }

    TEST(TodoChangeSignalPathTest, ATildeWithNoHomeStaysAsWritten) {
        HashMap<String, String> variables;
        variables["TODO_CHANGED_FILE"] = "~/x.json";
        EXPECT_EQ(Resolve(variables), Path("~/x.json"));
    }

}  // namespace BECore::Tests
