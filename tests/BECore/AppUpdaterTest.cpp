#include <BECore/File/File.h>
#include <BECore/Utils/ChildProcess.h>
#include <Common/AppFakeUpdate.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <Events/ApplicationEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/AppUpdate/AppBundle.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kOfferedBuild = 42;

#if defined(PLATFORM_MACOS)
        constexpr bool kHasMacTools = true;
#else
        constexpr bool kHasMacTools = false;
#endif

        class UpdateProbe : public SubscriptionHolder {
        public:
            UpdateProbe() {
                Subscribe<ApplicationEvents::QuitEvent, &UpdateProbe::OnQuit>(this);
                Subscribe<EditorToastEvent, &UpdateProbe::OnToast>(this);
            }

            size_t quits = 0;
            Vector<String> toasts;

        private:
            void OnQuit(const ApplicationEvents::QuitEvent&) {
                ++quits;
            }
            void OnToast(const EditorToastEvent& event) {
                toasts.push_back(event.text);
            }
        };

        /// A text field in an ImGui context of its own, typed into and not left
        class TypedField {
        public:
            TypedField() {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(640.0f, 480.0f);
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                Frame(true);
                Frame(false);
                io.AddInputCharactersUTF8("new");
                Frame(false);
            }

            ~TypedField() {
                ImGui::DestroyContext();
            }

            void Leave() {
                ImGui::ClearActiveID();
                Frame(false);
            }

        private:
            void Frame(bool focus) {
                ImGui::NewFrame();
                ImGui::Begin("Field");
                if (focus) {
                    ImGui::SetKeyboardFocusHere();
                }
                ImGui::InputText("##name", _text, sizeof(_text));
                ImGui::End();
                ImGui::Render();
            }

            char _text[16] = "";
        };

        ReleaseOffer Offer(StringView url = kUpdatePage, uint64_t build = kOfferedBuild) {
            return ReleaseOffer{.version = "9.0.0", .url = String(url.data(), url.size()), .build = build};
        }

        class AppUpdaterTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeEmptyDirectory(_root);
                _world.app = _root / "apps" / "Editor.app";
                WriteFile(_world.app / "build.txt", "old");
                _world.sessionFile = _root / "session.txt";
                _world.project = "/games/My Game";
            }

            void TearDown() override {
                AppUpdater::DestroyInstance();
                RemoveDirectory(_root);
            }

            AppUpdater& Updater() {
                return AppUpdater::GetInstance();
            }

            bool WaitFor(AppUpdateState state) {
                return WaitUntil([&] {
                    Updater().Update();
                    return Updater().GetState() == state;
                });
            }

            void StartWith(AppUpdateState expected) {
                Updater().SetServices(MakeUnique<FakeAppUpdateServices>(_world));
                Updater().Offer(kUpdateAddress, Offer());
                ASSERT_TRUE(WaitFor(expected));
            }

            void SignIn() {
                ASSERT_NO_FATAL_FAILURE(StartWith(AppUpdateState::NeedsSignIn));
                Updater().Advance();
                ASSERT_TRUE(WaitFor(AppUpdateState::Ready));
            }

            /// Whether the folder of the app holds the app alone, without a staging folder beside it
            bool IsAlone() const {
                size_t entries = 0;
                const auto walked = WalkDirectory(_world.app.Parent().View(), WalkMode::Folder, [&](StringView, FileKind) {
                    ++entries;
                    return true;
                });
                return walked.has_value() && entries == 1;
            }

            const Path _root = TestTempDirectory("AppUpdater");
            FakeUpdateWorld _world;
            UpdateProbe _probe;
        };

    }  // namespace

    TEST_F(AppUpdaterTest, ACopyOrAReleaseThatCannotUpdateStaysUnavailable) {
        const Pair<StringView, ReleaseOffer> releases[] = {
            {"https://releases.example/latest.json", Offer()},
            {kUpdateAddress, Offer("https://elsewhere.example/editor-mac/")},
            {kUpdateAddress, Offer(kUpdatePage, 0)},
        };
        for (const auto& [address, offer] : releases) {
            AppUpdater::DestroyInstance();
            Updater().SetServices(MakeUnique<FakeAppUpdateServices>(_world));
            Updater().Offer(address, offer);
            Updater().Advance();
            EXPECT_EQ(Updater().GetState(), AppUpdateState::Unavailable) << address.data();
        }

        AppUpdater::DestroyInstance();
        _world.inspectError = "it does not run from an .app";
        const LogRecorder log;
        Updater().SetServices(MakeUnique<FakeAppUpdateServices>(_world));
        Updater().Offer(kUpdateAddress, Offer());
        // The state stays what it was, so the log line is the one sign that Update() has applied the refusal
        ASSERT_TRUE(WaitUntil([&] {
            Updater().Update();
            LogEvent::Flush();
            return log.Find(LogLevel::Info, {"this copy does not update itself"}) != nullptr;
        }));
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::Unavailable);
        EXPECT_TRUE(_world.opened.empty());
    }

    TEST_F(AppUpdaterTest, SignsInThenDownloadsAndQuitsForTheCheckedBuild) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_EQ(_world.opened.size(), 1u);
        EXPECT_EQ(_probe.quits, 0u);

        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::Restarting));
        EXPECT_EQ(_probe.quits, 1u);

        const Optional<PendingAppInstall> install = Updater().TakePendingInstall();
        ASSERT_TRUE(install.has_value());
        AppUpdater::DestroyInstance();
        EXPECT_EQ(install->app.View(), _world.app.View());
        EXPECT_EQ(install->projectFolder, _world.project);
        EXPECT_EQ(ReadFile(install->candidate / "build.txt"), String("new"));
        EXPECT_TRUE(PathExists(install->staging));
    }

    TEST_F(AppUpdaterTest, TheLeftoversOfAnEarlierRunGoOnlyFromAReplaceableCopyThatRunsAlone) {
        const Path leftover = _root / "apps" / ".Editor.update-0123abcd";
        WriteFile(leftover / "old.app" / "build.txt", "older");
        const auto offerAgain = [this] {
            AppUpdater::DestroyInstance();
            StartWith(AppUpdateState::NeedsSignIn);
        };

        _world.runsTwice = true;
        ASSERT_NO_FATAL_FAILURE(offerAgain());
        EXPECT_TRUE(PathExists(leftover)) << "it may be the other copy's";

        _world.runsTwice = false;
        _world.refusal = "move the app to another folder";
        ASSERT_NO_FATAL_FAILURE(offerAgain());
        EXPECT_TRUE(PathExists(leftover));

        _world.refusal.clear();
        ASSERT_NO_FATAL_FAILURE(offerAgain());
        EXPECT_FALSE(PathExists(leftover));
        EXPECT_EQ(ReadFile(_world.app / "build.txt"), String("old"));
    }

    TEST_F(AppUpdaterTest, ACopyThatCannotBeReplacedSaysWhyAndStartsNothing) {
        _world.refusal = "move the app";
        ASSERT_NO_FATAL_FAILURE(StartWith(AppUpdateState::NeedsSignIn));
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::NeedsSignIn);
        EXPECT_TRUE(_world.opened.empty());
        ASSERT_EQ(_probe.toasts.size(), 1u);
        EXPECT_NE(StringView(_probe.toasts.front()).find("move the app"), StringView::npos);
    }

    TEST_F(AppUpdaterTest, AFailedStepLeavesNoFolderAndComesBackToTheOffer) {
        ASSERT_NO_FATAL_FAILURE(SignIn());

        _world.stageError = "not signed";
        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::Ready));
        EXPECT_TRUE(IsAlone());

        _world.stageError.clear();
        _world.downloadError = AppDownloadError::SignInAgain;
        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::NeedsSignIn));
        EXPECT_TRUE(IsAlone());
        EXPECT_EQ(_probe.quits, 0u);
    }

    TEST_F(AppUpdaterTest, ACancelEndsTheSignInAndTheDownload) {
        ASSERT_NO_FATAL_FAILURE(StartWith(AppUpdateState::NeedsSignIn));
        _world.hold = true;
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::SigningIn);
        Updater().Cancel();
        ASSERT_TRUE(WaitFor(AppUpdateState::NeedsSignIn));

        _world.hold = false;
        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::Ready));
        _world.hold = true;
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::Downloading);
        Updater().Cancel();
        ASSERT_TRUE(WaitFor(AppUpdateState::Ready));
        EXPECT_TRUE(IsAlone());
    }

    TEST_F(AppUpdaterTest, QuittingDuringADownloadWaitsForItAndLeavesNoFolder) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _world.hold = true;
        Updater().Advance();

        AppUpdater::DestroyInstance();
        EXPECT_TRUE(IsAlone());
    }

    TEST_F(AppUpdaterTest, UnsavedWorkAndASecondCopyHoldTheRestartAndTheBuildIsKept) {
        ASSERT_NO_FATAL_FAILURE(SignIn());

        _world.unsaved = {"Level"};
        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::Ready));
        ASSERT_FALSE(_probe.toasts.empty());
        EXPECT_NE(StringView(_probe.toasts.back()).find("Level"), StringView::npos);

        _world.unsaved.clear();
        _world.runsTwice = true;
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::Ready);
        EXPECT_EQ(_probe.quits, 0u);

        _world.runsTwice = false;
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::Restarting);
        EXPECT_EQ(_probe.quits, 1u);
        EXPECT_EQ(_world.downloads.load(), 1);
    }

    // The download ends while the person goes on working, and what a field holds is in no document that could count as unsaved
    TEST_F(AppUpdaterTest, TextStillBeingTypedHoldsTheRestartAndTheBuildIsKept) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        TypedField field;

        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::Ready));
        EXPECT_EQ(_probe.quits, 0u);
        ASSERT_FALSE(_probe.toasts.empty());
        EXPECT_NE(StringView(_probe.toasts.back()).find("Update and restart"), StringView::npos);

        field.Leave();
        Updater().Advance();
        EXPECT_EQ(Updater().GetState(), AppUpdateState::Restarting);
        EXPECT_EQ(_probe.quits, 1u);
        EXPECT_EQ(_world.downloads.load(), 1);
    }

    TEST_F(AppUpdaterTest, AQuitWithoutTheRestartDropsTheKeptBuild) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _world.unsaved = {"Level"};
        Updater().Advance();
        ASSERT_TRUE(WaitFor(AppUpdateState::Ready));

        AppUpdater::DestroyInstance();
        EXPECT_TRUE(IsAlone());
    }

    TEST_F(AppUpdaterTest, TheInstallSwapsTheAppAndAFailedSwapStartsTheOldOne) {
        const Path staging = _root / "apps" / ".Editor.update-1";
        const Path candidate = staging / "unpacked" / "BagiEngine.app";
        const PendingAppInstall install{.app = _world.app, .candidate = candidate, .staging = staging, .projectFolder = {}};
        Vector<String> command;
        const auto launch = [&](Span<const String> argv) -> std::expected<void, String> {
            command.assign(argv.begin(), argv.end());
            return {};
        };

        MakeDirectory(staging);
        InstallAppUpdate(install, launch);  // no candidate: the swap fails
        EXPECT_EQ(ReadFile(_world.app / "build.txt"), String("old"));
        ASSERT_FALSE(command.empty());
        EXPECT_EQ(command.back(), String(_world.app.View()));

        WriteFile(candidate / "build.txt", "new");
        InstallAppUpdate(install, launch);
        EXPECT_EQ(ReadFile(_world.app / "build.txt"), String("new"));
        EXPECT_EQ(command.back(), String(_world.app.View()));
    }

    TEST_F(AppUpdaterTest, AnOldAppThatCannotBePutBackIsOpenedInTheStagingFolderWhichStays) {
        const Path staging = _root / "apps" / ".Editor.update-1";
        const PendingAppInstall install{.app = _world.app, .candidate = staging / "unpacked" / "BagiEngine.app", .staging = staging, .projectFolder = {}};
        Vector<String> command;
        const auto launch = [&](Span<const String> argv) -> std::expected<void, String> {
            command.assign(argv.begin(), argv.end());
            return {};
        };
        // The app leaves its place, and then nothing moves: neither the new one in nor the old one back
        int renames = 0;
        const auto onlyTheFirst = [&renames](StringView from, StringView to) -> std::expected<void, String> {
            return renames++ == 0 ? RenameFile(from, to) : std::unexpected(String("the disk is gone"));
        };
        MakeDirectory(staging);

        InstallAppUpdate(install, launch, onlyTheFirst);

        const Path retired = MakeRetiredAppPath(staging);
        EXPECT_EQ(ReadFile(retired / "build.txt"), String("old"));
        ASSERT_EQ(command.size(), 7u);
        EXPECT_EQ(command[5], "") << "nothing for the script to remove";
        EXPECT_EQ(command.back(), String(retired.View()));
    }

    TEST(AppRelaunchTest, ThePathsAreArgumentsOfTheirOwnAndAProjectIsOpenedAgain) {
        const Vector<String> alone = MakeRelaunchCommand(7, Path("/Apps/My Editor.app"), Path("/Apps/.st'aging"), "");
        const Vector<String> project = MakeRelaunchCommand(7, Path("/Apps/My Editor.app"), Path(), "/games/My Game");
        ASSERT_EQ(alone.size(), 7u);
        EXPECT_EQ(alone[4], "7");
        EXPECT_EQ(alone[5], "/Apps/.st'aging");
        EXPECT_EQ(alone[6], "/Apps/My Editor.app");
        ASSERT_EQ(project.size(), 10u);
        EXPECT_EQ(project[2], alone[2]) << "the script takes no path";
        EXPECT_EQ(project[5], "");
        EXPECT_EQ(project[7], "--args");
        EXPECT_EQ(project[8], "--editor");
        EXPECT_EQ(project[9], "--project=/games/My Game");
    }

    TEST(AppRelaunchTest, TheScriptRemovesTheStagingFolderOnceTheProgramIsGone) {
        if (!kHasMacTools) {
            GTEST_SKIP() << "runs macOS tools";
        }
        const TestTempFolder folder{"app_relaunch"};
        const Path staging(folder.PathOf("a 'staging' folder"));
        WriteFile(staging / "old.app" / "build.txt", "old");
        // Above the largest process id, so there is nothing to wait for; the app is not there, so nothing is started
        const Vector<String> command = MakeRelaunchCommand(100'000'000, Path(folder.PathOf("Missing.app")), staging, "");

        const Vector<StringView> argv(command.begin(), command.end());
        const auto done = RunTool({argv.data(), argv.size()});
        ASSERT_TRUE(done.has_value()) << done.error().c_str();
        EXPECT_NE(done->exitCode, 0);
        EXPECT_FALSE(PathExists(staging));
    }

    TEST(AppProcessTest, ARunningProgramIsFoundByItsPath) {
        if (!kHasMacTools) {
            GTEST_SKIP() << "runs macOS tools";
        }
        // A program of the system, never a copy made here: macOS checks each new executable when it starts, and one removed
        // during that check can hang the checks of the whole machine
        constexpr StringView kProgram = "/bin/sleep";
        EXPECT_FALSE(IsRunByAnotherProcess("/bin/no-such-program"));

        ChildProcessOptions options;
        options.arguments = {String(kProgram), "30"};
        const auto child = ChildProcess::Start(std::move(options));
        ASSERT_TRUE(child.has_value()) << child.error().c_str();
        EXPECT_TRUE(IsRunByAnotherProcess(kProgram));
    }

}  // namespace BECore::Tests
