#include <BECore/FakeBagiCiRunner.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Projects/SendProjectPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The model over an open project of the test, with fake programs
        class SendProjectPanelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                auto list = MakeUnique<FakeBagiCiRunner>();
                auto send = MakeUnique<FakeBagiCiRunner>();
                _list = list.get();
                _send = send.get();
                _model.SetRunners(std::move(list), std::move(send));
                _model.SetFingerprintThread(FingerprintThread::Caller);
                _model.SetFileSystem(_files);
                _model.SetLibrary(_temp.PathOf("user"), _temp.PathOf("documents"));
                _model.SetUnsavedDocuments([this] { return _unsaved; });
                _project = WriteProject("Cats");
                ASSERT_TRUE(_files.SetProjectFolder(_project).has_value());
            }

            Path WriteProject(StringView name) {
                const Path folder = Path(_temp.PathOf("documents")) / name;
                WriteFile(folder / kProjectManifestFile, Format("<project name=\"{}\" startScene=\"Main\"/>\n", name));
                return folder;
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model.RunCommand(command.ToStringView(), argument));
                _model.Update();
            }

            static String Row(int64_t id, StringView madeAt) {
                return Format("{{\"id\": {}, \"project\": \"Cats\", \"kind\": \"project\", \"sha256\": \"ab\", \"note\": \"\", \"machine\": \"winpc\", "
                              "\"madeAt\": \"{}\", \"size\": 5, \"engineVersion\": null, \"contentVersion\": null}}",
                              id, madeAt);
            }

            void Listed(int64_t id, StringView madeAt) {
                _list->answer = BagiCiAnswer{0, Format("{{\"ok\": true, \"builds\": [{}]}}", Row(id, madeAt)), {}};
                _model.Update();
            }

            void Answered(int64_t id) {
                String build = Row(id, "2026-12-02T10:00:00Z");
                build.pop_back();
                _send->answer = BagiCiAnswer{0, Format("{{\"ok\": true, \"builds\": [{}, \"path\": \"x\", \"status\": \"sent\"}}], \"page\": null}}", build), {}};
                _model.Update();
            }

            const SendProjectPanelView& View() const {
                return _model.GetView();
            }

            ScopedBagiCi _bagiCi{true};
            TestTempFolder _temp{"BagiSendProjectPanelTest"};
            Path _project;
            FileSystem _files;
            Vector<String> _unsaved;
            FakeBagiCiRunner* _list = nullptr;
            FakeBagiCiRunner* _send = nullptr;
            SendProjectPanelModel _model;
        };

    }  // namespace

    TEST_F(SendProjectPanelTest, TheDialogNamesTheOpenProjectAndItsUnsavedDocuments) {
        _unsaved = {"scene:Main", "config:TextConfig"};

        Run(EditorCommandIds::kProjectSend);

        EXPECT_TRUE(View().open);
        EXPECT_EQ(View().name, "Cats");
        EXPECT_NE(View().unsaved.find("scene:Main, config:TextConfig"), String::npos) << View().unsaved.c_str();
        EXPECT_TRUE(View().canSend) << "the saved files may be sent";
        EXPECT_TRUE(_send->started.empty());
    }

    TEST_F(SendProjectPanelTest, AFolderOfTheArgumentIsSentAndTheUnsavedOfTheOpenOneAreNotIts) {
        const Path dogs = WriteProject("Dogs");
        _unsaved = {"scene:Main"};

        Run(EditorCommandIds::kProjectSend, dogs.View());
        Run(EditorCommandIds::kProjectSendStart);

        EXPECT_EQ(View().name, "Dogs");
        EXPECT_TRUE(View().unsaved.empty());
        ASSERT_EQ(_send->started.size(), 1u) << View().status.c_str();
        EXPECT_EQ(_send->started[0][2], Format("--project={}", dogs.View()));
    }

    TEST_F(SendProjectPanelTest, ASendShowsItsStagesAndOutlivesTheDialogUntilItNamesTheBuild) {
        Run(EditorCommandIds::kProjectSend);
        _model.RunCommand(PoolString(EditorCommandIds::kProjectSendStart).ToStringView(), {});
        _model.Update();
        _send->progress = {0.5f, false};
        _model.Update();
        EXPECT_TRUE(View().busy);
        EXPECT_FALSE(View().canSend);
        EXPECT_EQ(View().status, "Sending 'Cats': 50%");

        Run(EditorCommandIds::kProjectSendClose);
        Run(EditorCommandIds::kProjectSendStart);
        EXPECT_EQ(_send->started.size(), 1u) << "one at a time";
        Answered(9);
        Run(EditorCommandIds::kProjectSend);

        EXPECT_FALSE(View().busy);
        EXPECT_EQ(View().sent, "Sent as #9 of 'Cats'");
        EXPECT_TRUE(ReadProjectBuildRecord(_project).has_value());

        Run(EditorCommandIds::kProjectSendClose);
        Run(EditorCommandIds::kProjectSend);
        EXPECT_TRUE(View().sent.empty()) << "a result that was seen does not come back";
    }

    TEST_F(SendProjectPanelTest, AFailedSendSaysWhyAndACancelledOneSaysSo) {
        Run(EditorCommandIds::kProjectSend);
        Run(EditorCommandIds::kProjectSendStart);
        _send->answer = BagiCiAnswer{2, {}, "not signed in"};
        _model.Update();
        EXPECT_FALSE(View().busy);
        EXPECT_NE(View().status.find("not signed in"), String::npos) << View().status.c_str();
        EXPECT_TRUE(View().sent.empty());

        Run(EditorCommandIds::kProjectSendStart);
        Run(EditorCommandIds::kProjectSendCancel);
        EXPECT_TRUE(_send->cancelled);
        _send->answer = BagiCiAnswer{1, "{\"ok\": false, \"error\": \"stopped\", \"builds\": []}", {}};
        _model.Update();
        EXPECT_FALSE(View().busy);
        EXPECT_NE(View().status.find("cancelled"), String::npos) << View().status.c_str();
    }

    TEST_F(SendProjectPanelTest, ANewerOrUnknownVersionInTheBuildsIsWarnedOfAndBlocksNothing) {
        Run(EditorCommandIds::kProjectSend);
        Listed(8, "2026-12-01T10:00:00Z");
        EXPECT_NE(View().warning.find("not known to come from"), String::npos) << View().warning.c_str();
        EXPECT_TRUE(View().canSend);

        const ProjectBuildRecord record{"Cats", 7, "ab", "mac", "2026-11-30T10:00:00Z", {}, {}};
        ASSERT_TRUE(WriteProjectBuildRecord(_project, record).has_value());
        Run(EditorCommandIds::kProjectSend);
        Listed(8, "2026-12-01T10:00:00Z");
        EXPECT_NE(View().warning.find("a newer version"), String::npos) << View().warning.c_str();
        EXPECT_NE(View().warning.find("winpc"), String::npos) << View().warning.c_str();

        Run(EditorCommandIds::kProjectSend);
        Listed(7, "2026-11-30T10:00:00Z");
        EXPECT_TRUE(View().warning.empty()) << View().warning.c_str();

        Run(EditorCommandIds::kProjectSend);
        _list->answer = BagiCiAnswer{2, {}, "offline"};
        _model.Update();
        EXPECT_TRUE(View().warning.empty());
    }

    TEST_F(SendProjectPanelTest, WithoutTheProgramNothingStarts) {
        SetBagiCiForTests(std::nullopt);

        Run(EditorCommandIds::kProjectSend);
        Run(EditorCommandIds::kProjectSendStart);

        EXPECT_TRUE(_list->started.empty());
        EXPECT_TRUE(_send->started.empty());
        EXPECT_NE(View().status.find("bagi-ci"), String::npos) << View().status.c_str();
    }

    TEST_F(SendProjectPanelTest, WithNoProjectItSaysToOpenOne) {
        FileSystem none;
        _model.SetFileSystem(none);

        Run(EditorCommandIds::kProjectSend);
        Run(EditorCommandIds::kProjectSendStart);

        EXPECT_TRUE(View().open);
        EXPECT_TRUE(View().noProject);
        EXPECT_FALSE(View().canSend);
        EXPECT_TRUE(_send->started.empty());
    }

}  // namespace BECore::Tests
