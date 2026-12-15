#include <BECore/File/File.h>
#include <BECore/RefCounted/New.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Todo/TodoWorkersModel.h>
#include <chrono>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAnswer = R"({"store": "off", "usage": {"total": {"total": 2500000}, "recent": {"total": 12000}, "recentMinutes": 10},
            "workers": [
                {"name": "w1", "active": true, "head": {"branch": "todo/x", "commit": "abc123"}, "dirty": true,
                 "entry": {"id": "e-1", "title": "A title", "status": "in progress", "progress": {"text": "3/5", "detail": "WP 3"}},
                 "queue": ["q-1", "q-2"], "usage": {"total": {"total": 1500000}, "recent": {"total": 3200}}},
                {"name": "w2", "waiting": true},
                {"name": "w3", "limited": {"until": "later"}},
                {"name": "w4"}]})";
        constexpr StringView kOtherAnswer = R"({"store": "ok", "workers": [{"name": "only", "stopped": true}]})";

        double gNow = 0.0;

        double FakeNow() {
            return gNow;
        }

        /// A source that answers when the test says so; `Cancel` drops what it would have answered, as the real one does
        class FakeSource : public ITodoWorkersSource {
        public:
            [[nodiscard]] bool IsAvailable() const override {
                return available;
            }

            [[nodiscard]] std::expected<void, String> Start() override {
                if (!available || running) {
                    return std::unexpected(String("refused"));
                }
                ++starts;
                running = true;
                return {};
            }

            [[nodiscard]] Optional<std::expected<String, String>> TakeAnswer() override {
                Optional<std::expected<String, String>> taken = std::move(answer);
                answer.reset();
                if (taken) {
                    running = false;
                }
                return taken;
            }

            void Cancel() override {
                running = false;
                answer.reset();
                ++cancels;
            }

            [[nodiscard]] bool IsRunning() const override {
                return running;
            }

            void Finish(StringView text) {
                answer = std::expected<String, String>(String(text));
            }

            void Fail(StringView sentence) {
                answer = std::unexpected(String(sentence));
            }

            bool available = true;
            bool running = false;
            int starts = 0;
            int cancels = 0;
            Optional<std::expected<String, String>> answer;
        };

        class TodoWorkersModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                gNow = 100.0;
                auto source = MakeUnique<FakeSource>();
                _source = source.get();
                _model = New<TodoWorkersModel>();
                _model->SetClock(&FakeNow);
                _model->SetChangedFile(Path(_folder.PathOf("changed.json")));
                _model->SetSource(std::move(source));
                _model->Initialize();
                _model->OnOpenChanged(true);
            }

            void TearDown() override {
                _model.Reset();
            }

            TodoWorkersView& View() {
                return const_cast<TodoWorkersView&>(_model->GetView());
            }

            /// What the tab does when it is drawn selected
            void ShowTab(bool shown = true) {
                View().shown = shown;
            }

            void Frames(int count = 3) {
                for (int i = 0; i < count; ++i) {
                    _model->Update();
                }
            }

            /// The tab is shown, the one ask is made and answered with @p text
            void ReadOnce(StringView text = kAnswer) {
                ShowTab();
                Frames(1);
                _source->Finish(text);
                Frames(2);
            }

            /// @p seconds pass in steps of one, each a frame
            void Wait(double seconds) {
                for (double passed = 0.0; passed < seconds; passed += 1.0) {
                    gNow += 1.0;
                    _model->Update();
                }
            }

            bool Run(PoolString command) {
                return _model->RunCommand(command.ToStringView(), {});
            }

            void Touch(int seconds) {
                WriteFile(Path(_folder.PathOf("changed.json")), "{}");
                SetWriteTime(Path(_folder.PathOf("changed.json")), std::chrono::seconds(seconds));
            }

            TestTempFolder _folder{"BagiTodoWorkersModelTest"};
            FakeSource* _source = nullptr;
            IntrusivePtr<TodoWorkersModel> _model;
        };

    }  // namespace

    TEST_F(TodoWorkersModelTest, WithoutAScriptTheTabIsUnavailableAndNothingIsAsked) {
        _source->available = false;
        ShowTab();
        Frames();
        EXPECT_FALSE(_model->GetView().available);
        EXPECT_EQ(_source->starts, 0);
    }

    TEST_F(TodoWorkersModelTest, ATabThatIsNotShownAsksNothing) {
        Frames();
        EXPECT_TRUE(_model->GetView().available);
        EXPECT_EQ(_source->starts, 0);
        Wait(200);
        EXPECT_EQ(_source->starts, 0);
    }

    TEST_F(TodoWorkersModelTest, TheShownTabAsksAtOnceAndShowsTheRows) {
        ShowTab();
        Frames(1);
        EXPECT_EQ(_source->starts, 1);
        EXPECT_EQ(_model->GetView().statusText, "Reading the workers...");
        _source->Finish(kAnswer);
        Frames(2);

        const TodoWorkersView& view = _model->GetView();
        ASSERT_EQ(view.rows.size(), 4u);
        EXPECT_TRUE(view.hasRows);
        EXPECT_TRUE(view.emptyText.empty());
        EXPECT_TRUE(StringView(view.statusText).starts_with("Read at "));
        EXPECT_EQ(view.summaryText, "Workers: 4, running: 1, tokens: 2.5M (12.0K in 10 min)");

        const TodoWorkerRow& running = view.rows[0];
        EXPECT_EQ(running.name, "w1");
        EXPECT_EQ(running.state, "running");
        EXPECT_EQ(running.style, PanelTextStyle::Success);
        EXPECT_EQ(running.entry, "e-1");
        EXPECT_EQ(running.entryTip, "A title\nin progress\nWP 3");
        EXPECT_EQ(running.progress, "3/5");
        EXPECT_EQ(running.queue, "2: q-1");
        EXPECT_EQ(running.queueTip, "q-1, q-2");
        EXPECT_EQ(running.tokens, "1.5M (3.2K in 10 min)");
        EXPECT_EQ(running.tooltip, "todo/x at abc123\nuncommitted changes");
        EXPECT_EQ(view.rows[1].state, "waiting");
        EXPECT_EQ(view.rows[1].style, PanelTextStyle::Warning);
        EXPECT_EQ(view.rows[2].state, "limited");
        EXPECT_EQ(view.rows[2].style, PanelTextStyle::Error);
        EXPECT_EQ(view.rows[3].state, "idle");
        EXPECT_EQ(view.rows[3].style, PanelTextStyle::Disabled);
        EXPECT_TRUE(view.rows[3].entry.empty());
        EXPECT_TRUE(view.rows[3].queue.empty());

        // `store: off` says why the titles and progress of other rows may be missing
        EXPECT_TRUE(view.hasStoreNote);
        EXPECT_FALSE(view.storeNote.empty());
    }

    TEST_F(TodoWorkersModelTest, AnAnswerWithoutRowsSaysSo) {
        ReadOnce(R"({"store": "ok", "workers": []})");
        const TodoWorkersView& view = _model->GetView();
        EXPECT_FALSE(view.hasRows);
        EXPECT_FALSE(view.emptyText.empty());
        EXPECT_FALSE(view.hasStoreNote);
        EXPECT_FALSE(view.hasError);
    }

    TEST_F(TodoWorkersModelTest, ASettledFrameRebuildsAndAllocatesNothing) {
        ReadOnce();
        const uint32_t rebuilds = _model->GetRowRebuilds();
        EXPECT_EQ(rebuilds, 1u);
        ExpectNoAllocations([&] { Frames(10); });
        EXPECT_EQ(_model->GetRowRebuilds(), rebuilds);
        EXPECT_EQ(_source->starts, 1);
    }

    TEST_F(TodoWorkersModelTest, ItAsksAgainOnlyAfterThePollTime) {
        ReadOnce();
        Wait(kTodoWorkersPollSeconds - 2.0);
        EXPECT_EQ(_source->starts, 1);
        Wait(3.0);
        EXPECT_EQ(_source->starts, 2);
    }

    TEST_F(TodoWorkersModelTest, ThePollIsCountedFromTheAnswerNotFromTheAsk) {
        ShowTab();
        Frames(1);
        gNow += kTodoWorkersPollSeconds - 1.0;
        Frames(1);
        _source->Finish(kAnswer);
        Frames(1);
        Wait(kTodoWorkersPollSeconds - 2.0);
        EXPECT_EQ(_source->starts, 1);
    }

    TEST_F(TodoWorkersModelTest, AChangeOfTheSignalFileAsksAgainButNotOftenerThanTheGap) {
        Touch(1000);
        ReadOnce();
        Wait(kTodoWorkersMinGapSeconds + 1.0);
        EXPECT_EQ(_source->starts, 1);
        Touch(2000);
        Wait(kTodoSignalCheckSeconds + 1.0);
        EXPECT_EQ(_source->starts, 2);
        _source->Finish(kOtherAnswer);
        Frames(2);
        // A change right after the answer waits for the gap counted from the ask
        Touch(3000);
        gNow += kTodoSignalCheckSeconds + 0.5;
        Frames(1);
        EXPECT_EQ(_source->starts, 2);
        Wait(kTodoWorkersMinGapSeconds);
        EXPECT_EQ(_source->starts, 3);
    }

    TEST_F(TodoWorkersModelTest, RefreshAsksAtOnceAndNeverTwiceAtTheSameTime) {
        ReadOnce();
        EXPECT_TRUE(Run(EditorCommandIds::kTodoWorkersRefresh));
        Frames(1);
        EXPECT_EQ(_source->starts, 2);
        EXPECT_TRUE(Run(EditorCommandIds::kTodoWorkersRefresh));
        Frames(3);
        EXPECT_EQ(_source->starts, 2);
        _source->Finish(kOtherAnswer);
        Frames(3);
        // The refresh that came while a read ran is not kept for later
        EXPECT_EQ(_source->starts, 2);
        EXPECT_EQ(_model->GetView().rows.size(), 1u);
    }

    TEST_F(TodoWorkersModelTest, UnknownCommandsAreNotTaken) {
        EXPECT_FALSE(_model->RunCommand("todo.refresh", {}));
        EXPECT_FALSE(_model->RunCommand("todo.entries.select", "a"));
    }

    TEST_F(TodoWorkersModelTest, RefreshOfAClosedPanelDoesNothing) {
        ShowTab();
        Frames(1);
        _source->Finish(kAnswer);
        Frames(2);
        _model->OnOpenChanged(false);
        EXPECT_TRUE(Run(EditorCommandIds::kTodoWorkersRefresh));
        _model->OnOpenChanged(true);
        ShowTab();
        Frames(3);
        EXPECT_EQ(_source->starts, 1);
    }

    TEST_F(TodoWorkersModelTest, AFailedReadKeepsTheRowsAndSaysWhy) {
        ReadOnce();
        Run(EditorCommandIds::kTodoWorkersRefresh);
        Frames(1);
        _source->Fail("the command exited with 3");
        Frames(2);
        const TodoWorkersView& view = _model->GetView();
        EXPECT_TRUE(view.hasError);
        EXPECT_NE(view.errorText.find("exited with 3"), String::npos);
        EXPECT_EQ(view.rows.size(), 4u);
        EXPECT_TRUE(StringView(view.statusText).starts_with("Read at "));

        // The next good answer takes the error away
        Run(EditorCommandIds::kTodoWorkersRefresh);
        Frames(1);
        _source->Finish(kOtherAnswer);
        Frames(2);
        EXPECT_FALSE(view.hasError);
        EXPECT_TRUE(view.errorText.empty());
        EXPECT_EQ(view.rows.size(), 1u);
    }

    TEST_F(TodoWorkersModelTest, AnAnswerThatIsNoListIsAnErrorThatQuotesNothing) {
        ReadOnce("this is not json at all");
        const TodoWorkersView& view = _model->GetView();
        EXPECT_TRUE(view.hasError);
        EXPECT_EQ(view.errorText.find("this is not json"), String::npos);
        EXPECT_FALSE(view.hasRows);
    }

    TEST_F(TodoWorkersModelTest, AFailedStartIsNotRetriedEveryFrame) {
        ShowTab();
        _source->running = true;
        Frames(5);
        EXPECT_TRUE(_model->GetView().hasError);
        EXPECT_EQ(_source->starts, 0);
        _source->running = false;
        Frames(5);
        EXPECT_EQ(_source->starts, 0);
        Wait(kTodoWorkersPollSeconds);
        EXPECT_EQ(_source->starts, 1);
    }

    TEST_F(TodoWorkersModelTest, HidingTheTabCancelsTheReadAndShowingItAsksAgain) {
        ShowTab();
        Frames(1);
        ASSERT_TRUE(_source->running);
        ShowTab(false);
        Frames(1);
        EXPECT_FALSE(_source->running);
        EXPECT_EQ(_source->cancels, 1);
        EXPECT_TRUE(_model->GetView().statusText.empty());
        Wait(10);
        EXPECT_EQ(_source->starts, 1);
        ShowTab();
        Frames(1);
        EXPECT_EQ(_source->starts, 2);
    }

    TEST_F(TodoWorkersModelTest, ClosingThePanelCancelsTheReadAndClearsShown) {
        ShowTab();
        Frames(1);
        _source->Finish(kAnswer);
        _model->OnOpenChanged(false);
        EXPECT_EQ(_source->cancels, 1);
        EXPECT_FALSE(_model->GetView().shown);

        // What the cancelled read would have said never arrives
        _model->OnOpenChanged(true);
        ShowTab();
        Frames(3);
        EXPECT_EQ(_source->starts, 2);
        EXPECT_FALSE(_model->GetView().hasRows);
    }

    TEST_F(TodoWorkersModelTest, ACancelledReadLeavesTheTimeOfTheRowsShown) {
        ReadOnce();
        const String readAt = _model->GetView().statusText;
        Run(EditorCommandIds::kTodoWorkersRefresh);
        Frames(1);
        EXPECT_EQ(_model->GetView().statusText, "Reading the workers...");
        ShowTab(false);
        Frames(1);
        EXPECT_EQ(_model->GetView().statusText, readAt);
        EXPECT_EQ(_model->GetView().rows.size(), 4u);
    }

}  // namespace BECore::Tests
