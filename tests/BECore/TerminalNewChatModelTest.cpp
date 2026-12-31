// The "New chat" dialog's model: the programs a chat can run, and what a pick or a cancel does.

#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/ToastRecorder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/McpConnect/EditorAgents.h>
#include <Widgets/Terminal/TerminalChatEvents.h>
#include <Widgets/Terminal/TerminalNewChatModel.h>
#include <Widgets/Terminal/TerminalSettings.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<TerminalChatRequestEvent, &Recorder::OnRequest>(this);
            }

            void OnRequest(const TerminalChatRequestEvent& event) {
                kinds.push_back(event.kind);
            }

            Vector<PoolString> kinds;
            ToastRecorder toasts;
        };

        const TerminalNewChatRow* FindRow(const TerminalNewChatModel& model, StringView key) {
            for (const TerminalNewChatRow& row : model.GetView().launchers) {
                if (row.key == key) {
                    return &row;
                }
            }
            return nullptr;
        }

    }  // namespace

    class TerminalNewChatModelTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _folder = MakeUnique<TestTempFolder>("new_chat");
            _file = Path(_folder->PathOf(kTerminalSettingsFile.data()));
            _model = New<TerminalNewChatModel>();
            _model->SetSettingsFile(_file);
            // Only the Shell and OpenCode are "on the PATH"
            _model->SetProgramFinder([](StringView program) -> Optional<String> {
                if (program == "opencode") {
                    return String("/usr/bin/opencode");
                }
                return std::nullopt;
            });
        }

        UniquePtr<TestTempFolder> _folder;
        Path _file;
        IntrusivePtr<TerminalNewChatModel> _model;
    };

    TEST_F(TerminalNewChatModelTest, TheDialogListsEveryProgramAndGreysTheMissingOnesWithTheirReasonAsTheTooltip) {
        EXPECT_FALSE(_model->GetView().open);
        ASSERT_TRUE(_model->RunCommand("terminal.newChat", ""));

        EXPECT_TRUE(_model->GetView().open);
        ASSERT_EQ(_model->GetView().launchers.size(), 4u);
        const TerminalNewChatRow* shell = FindRow(*_model, "shell");
        const TerminalNewChatRow* claude = FindRow(*_model, "claude");
        const TerminalNewChatRow* opencode = FindRow(*_model, "opencode");
        ASSERT_NE(shell, nullptr);
        ASSERT_NE(claude, nullptr);
        ASSERT_NE(opencode, nullptr);
        EXPECT_TRUE(shell->available);
        EXPECT_TRUE(opencode->available);
        EXPECT_TRUE(opencode->whyNot.empty());
        EXPECT_FALSE(claude->available);
        EXPECT_NE(claude->whyNot.find("claude"), String::npos) << claude->whyNot.c_str() << ": the tooltip names the program";
    }

    TEST_F(TerminalNewChatModelTest, TheLastPickIsMarked) {
        TerminalSettings saved;
        saved.launcher = "opencode"_intern;
        ASSERT_TRUE(WriteTerminalSettings(_file, saved));

        ASSERT_TRUE(_model->RunCommand("terminal.newChat", ""));

        ASSERT_NE(FindRow(*_model, "opencode"), nullptr);
        EXPECT_FALSE(FindRow(*_model, "opencode")->note.empty());
        EXPECT_TRUE(FindRow(*_model, "shell")->note.empty());
    }

    TEST_F(TerminalNewChatModelTest, APickEmitsTheRequestWithItsKindAndClosesTheDialog) {
        ASSERT_TRUE(_model->RunCommand("terminal.newChat", ""));
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.startChat", "opencode"));

        ASSERT_EQ(recorder.kinds.size(), 1u);
        EXPECT_EQ(recorder.kinds[0], "opencode"_intern);
        EXPECT_FALSE(_model->GetView().open);
    }

    TEST_F(TerminalNewChatModelTest, ACancelClosesTheDialogAndEmitsNothing) {
        ASSERT_TRUE(_model->RunCommand("terminal.newChat", ""));
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.newChatCancel", ""));

        EXPECT_FALSE(_model->GetView().open);
        EXPECT_TRUE(recorder.kinds.empty());
    }

    TEST_F(TerminalNewChatModelTest, AKeyThatIsNoProgramIsAToastAndNoRequest) {
        ASSERT_TRUE(_model->RunCommand("terminal.newChat", ""));
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.startChat", "nonsense"));

        EXPECT_TRUE(recorder.kinds.empty());
        EXPECT_EQ(recorder.toasts.recorded.size(), 1u);
        EXPECT_EQ(recorder.toasts.Count(ToastLevel::Warning), 1u);
        EXPECT_FALSE(_model->GetView().open);
    }

    TEST_F(TerminalNewChatModelTest, TheAgentsOfTheUserFileBesideTheSettingsAreListedAndStarted) {
        _folder->Write(kEditorAgentsFileName.data(), R"(<root>
            <agent key="claude" label="My Claude" program="claude"/>
            <agent key="mine" label="Mine" program="opencode"/>
        </root>)");
        ASSERT_TRUE(_model->RunCommand("terminal.newChat", ""));

        ASSERT_EQ(_model->GetView().launchers.size(), 5u);
        EXPECT_EQ(_model->GetView().launchers.back().key, "mine");
        EXPECT_TRUE(_model->GetView().launchers.back().available);
        ASSERT_NE(FindRow(*_model, "claude"), nullptr);
        EXPECT_EQ(FindRow(*_model, "claude")->label, "My Claude");
        EXPECT_FALSE(FindRow(*_model, "claude")->available);

        Recorder recorder;
        EXPECT_TRUE(_model->RunCommand("terminal.startChat", "mine"));
        ASSERT_EQ(recorder.kinds.size(), 1u);
        EXPECT_EQ(recorder.kinds[0], "mine"_intern);
    }

    TEST_F(TerminalNewChatModelTest, ACommandOfAnotherModelIsNotAnswered) {
        EXPECT_FALSE(_model->RunCommand("terminal.begin", ""));
    }

}  // namespace BECore::Tests
