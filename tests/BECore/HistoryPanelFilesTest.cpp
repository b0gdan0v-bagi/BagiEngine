// The History panel's Project files tab: its rows over the restore points of a project folder, a restore through the panel's commands, and the refusals.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LockedFile.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HistoryPanelModel.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFirst = "assets/scripts/a.luau";
        constexpr StringView kSecond = "assets/scripts/b.luau";
        constexpr StringView kAdded = "assets/scripts/c.luau";
        constexpr int kSteadyFrames = 8;

        class HistoryPanelModelFilesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().BeginEditing();
                _folder = TestTempDirectory("BagiEngineHistoryPanelFilesTest");
                RemoveDirectory(_folder);
                _project = _folder / "project";
                WriteFile(_project / "project.xml", R"(<project name="Test" startScene="Main"/>)");
                WriteFile(_project / kFirst, "return 1");
                WriteFile(_project / kSecond, "return 1");
                MakeEmptyDirectory(_folder / "root");
                _fileSystem.AddContentRoot(_folder / "root");
                ASSERT_TRUE(_fileSystem.SetProjectFolder(_project).has_value());
                _fileSystem.Initialize();
                _model = New<HistoryPanelModel>();
            }

            void TearDown() override {
                _model.Reset();
                ProjectHistorySession::GetInstance().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                RemoveDirectory(_folder);
            }

            /// The history of the project with two points: the files as opened, then both scripts changed
            void Connect() {
                ProjectHistorySession::GetInstance().Connect(_service, _fileSystem);
                WriteFile(_project / kFirst, "return 2 -- first");
                WriteFile(_project / kSecond, "return 2 -- second");
                _model->Update();
            }

            template <class TCommand>
            bool Run(const TCommand& command, StringView argument = {}) {
                const bool owned = _model->RunCommand(command.View(), argument);
                _model->Update();
                return owned;
            }

            /// Run() inside a control call of @p client, which is where `editor_command` emits a row
            template <class TCommand>
            void RunAs(const IntrusivePtr<ControlClient>& client, const TCommand& command, StringView argument = {}) {
                _service.RegisterHandler("panel_command", [this, &command, argument](ControlCall& call) {
                    EXPECT_TRUE(_model->RunCommand(command.View(), argument));
                    call.ReplyEmpty();
                });
                _service.Post(MakeRequestText(1, "panel_command", {}), [](const String&) {}, client);
                _service.Drain();
                _service.UnregisterHandler("panel_command");
                _model->Update();
            }

            [[nodiscard]] static String NewestAuthor() {
                const ProjectHistory* const history = ProjectHistorySession::GetInstance().FindHistory();
                if (history == nullptr) {
                    return "<off>";
                }
                const auto points = history->Points();
                return points && !points->empty() ? points->front().author : String("<none>");
            }

            const HistoryPanelView& View() const {
                return _model->GetView();
            }

            String Read(StringView path) const {
                return ReadFile(_project / path);
            }

            Path _folder;
            Path _project;
            FileSystem _fileSystem;
            ControlService _service;
            IntrusivePtr<HistoryPanelModel> _model;
        };

        TEST_F(HistoryPanelModelFilesTest, WithNoHistoryTheTabSaysWhy) {
            _model->Update();

            EXPECT_FALSE(View().hasHistory);
            EXPECT_EQ(StringView(View().filesOff), ProjectHistorySession::GetInstance().GetOffReason());
            EXPECT_TRUE(View().points.empty());
        }

        TEST_F(HistoryPanelModelFilesTest, ARestoreAsksWithWhatWouldChangeAndThenBringsAllOfItBack) {
            Connect();
            ASSERT_EQ(View().points.size(), 1u);

            EXPECT_TRUE(Run(EditorCommandIds::kHistoryRestore, View().points.front().point));

            ASSERT_TRUE(View().asking);
            ASSERT_EQ(View().changes.size(), 2u);
            EXPECT_EQ(StringView(View().changes[0].path), kFirst);
            EXPECT_EQ(Read(kFirst), "return 2 -- first") << "asking writes nothing";
            ASSERT_EQ(View().points.size(), 2u) << "what changed since the open is a point of its own";
            EXPECT_EQ(View().points.front().files, "2");

            EXPECT_TRUE(Run(EditorCommandIds::kHistoryRestoreConfirm));

            EXPECT_FALSE(View().asking);
            EXPECT_FALSE(View().outcome.empty());
            EXPECT_EQ(Read(kFirst), "return 1");
            EXPECT_EQ(Read(kSecond), "return 1");
            EXPECT_EQ(View().points.size(), 3u);
            EXPECT_EQ(NewestAuthor(), "") << "the person's own restore is no client's";
            EXPECT_EQ(_service.FileTouches().Size(), 0u);
        }

        TEST_F(HistoryPanelModelFilesTest, ARestoreAnAgentRunsIsItsOwnAndListed) {
            Connect();
            const String opened = View().points.front().point;
            WriteFile(_project / kAdded, "return 3");
            const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("agent");

            RunAs(agent, EditorCommandIds::kHistoryRestore, opened);
            ASSERT_TRUE(View().canConfirm);
            RunAs(agent, EditorCommandIds::kHistoryRestoreConfirm);

            EXPECT_EQ(Read(kFirst), "return 1");
            EXPECT_EQ(NewestAuthor(), "agent");
            bool removedListed = false;
            const ControlFileTouches& touches = _service.FileTouches();
            for (size_t i = 0; i < touches.Size(); ++i) {
                removedListed = removedListed || (StringView(touches.At(i).path) == kAdded && touches.At(i).pastUndo);
            }
            EXPECT_TRUE(removedListed);
        }

        TEST_F(HistoryPanelModelFilesTest, OneListedFileIsRestoredAloneAndACancelRestoresNothing) {
            Connect();
            const String opened = View().points.front().point;
            Run(EditorCommandIds::kHistoryRestore, opened);
            Run(EditorCommandIds::kHistoryRestoreCancel);
            EXPECT_FALSE(View().asking);
            Run(EditorCommandIds::kHistoryRestoreConfirm);
            Run(EditorCommandIds::kHistoryRestoreFile, kFirst);
            EXPECT_EQ(Read(kFirst), "return 2 -- first") << "no question is open";

            Run(EditorCommandIds::kHistoryRestore, opened);
            Run(EditorCommandIds::kHistoryRestoreFile, "project.xml");
            EXPECT_TRUE(View().asking) << "a file the question does not list is not restored";
            Run(EditorCommandIds::kHistoryRestoreFile, kSecond);

            EXPECT_FALSE(View().asking);
            EXPECT_EQ(Read(kFirst), "return 2 -- first");
            EXPECT_EQ(Read(kSecond), "return 1");
        }

        TEST_F(HistoryPanelModelFilesTest, DuringAPlayNoRowRestoresAndTheQuestionSaysWhy) {
            Connect();
            const String opened = View().points.front().point;
            CoreManager::GetPlaySession().Reset();  // a session starts in Play
            _model->Update();

            EXPECT_TRUE(View().isBlocked);
            EXPECT_FALSE(View().points.front().canRestore);

            Run(EditorCommandIds::kHistoryRestore, opened);
            EXPECT_TRUE(View().isRefused);
            EXPECT_FALSE(View().canConfirm);
            Run(EditorCommandIds::kHistoryRestoreConfirm);
            EXPECT_EQ(Read(kFirst), "return 2 -- first");
        }

        TEST_F(HistoryPanelModelFilesTest, AnUnsavedDocumentRefusesTheRestoreInTheQuestion) {
            Connect();
            const EditorDocumentsHandle handle = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& out) {
                EditorDocumentState& state = out.emplace_back();
                state.id = "config/Unsaved";
                state.dirty = true;
            });

            Run(EditorCommandIds::kHistoryRestore, View().points.front().point);

            EXPECT_TRUE(View().isRefused);
            EXPECT_NE(StringView(View().refusal).find("config/Unsaved"), StringView::npos);
            EXPECT_FALSE(View().changes.front().canRestore);
            Run(EditorCommandIds::kHistoryRestoreFile, kFirst);
            EXPECT_EQ(Read(kFirst), "return 2 -- first");
        }

        TEST_F(HistoryPanelModelFilesTest, TheTabSaysWhatTheLastPointLacks) {
            {
                WriteFile(_project / kAdded, "return 3");
                const LockedFile lock(_project / kAdded);
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                Connect();
                EXPECT_FALSE(View().captureProblem.empty());
                EXPECT_NE(StringView(View().captureProblem).find(kAdded), StringView::npos);
            }
            Run(EditorCommandIds::kHistoryRestore, View().points.front().point);

            EXPECT_TRUE(View().captureProblem.empty());
            EXPECT_TRUE(View().captureProblem.empty());
        }

        TEST_F(HistoryPanelModelFilesTest, AnUpdateWithNothingNewAllocatesNothing) {
            Connect();
            Run(EditorCommandIds::kHistoryRestore, View().points.front().point);

            ExpectNoAllocations([&] {
                for (int i = 0; i < kSteadyFrames; ++i) {
                    _model->Update();
                }
            });
        }

    }  // namespace

}  // namespace BECore::Tests
