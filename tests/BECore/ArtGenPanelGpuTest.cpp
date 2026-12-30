#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <Common/AllocCheck.h>
#include <Common/ArtGenGpuAnswers.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenJobKinds.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuLogin.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

/// The Generate panel over "My GPU machine": what the person reads in each state, and the sign-in
namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://box.tail1.ts.net:8443";
        constexpr StringView kOtherUrl = "https://build.example.org";
        constexpr StringView kOnline = R"({"machine": {"state": "online", "note": "one order before yours"}, "presets": ["sprite"]})";
        constexpr int kFrames = 16;

    }  // namespace

    class ArtGenPanelGpuTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        ArtGenPanelGpuTest() : _session([this] { return _seconds; }) {}

        void SetUp() override {
            MakeEmptyDirectory(App());
            ArtGenPanelServices services;
            services.session = &_session;
            services.control = &_service;
            services.controlStatus = [] { return ControlServerStatus{}; };
            services.clock = [this] { return _seconds; };
            // The clipboard answers at once; the model takes the answer in its next Update, as with the engine's
            services.readClipboard = [this](ClipboardCallback callback) {
                ++_clipboardReads;
                callback(ClipboardText{_clipboard.empty() ? ClipboardStatus::Empty : ClipboardStatus::Ok, _clipboard});
            };
            _model.SetServices(std::move(services));
            _model.Initialize();

            auto server = MakeUnique<FakeArtGenGpuServer>();
            _server = server.get();
            _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, String(kOnline));
            _server->Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
            Serve("queued");
            _session.SetAppRoot(App().View());
            // The downloaded editor: no generation service of its own
            _session.SetLocalServiceAvailable(false);
            _session.EnableGpu(std::move(server), User(), Path(__FILE__).Parent().Parent().Parent() / "tools" / "artgen");
        }

        Path App() const {
            return Path(_folder.PathOf("game"));
        }

        Path User() const {
            return Path(_folder.PathOf("user"));
        }

        void Serve(StringView state, const Vector<ArtGenGpuMadeFile>& files = {}) {
            _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath("o1"), 200, ArtGenGpuOrderAnswer("o1", state, files));
            for (size_t n = 0; n < files.size(); ++n) {
                _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath("o1", static_cast<uint32_t>(n)), 200, files[n].bytes);
            }
        }

        /// Frames at one later moment, until everything that is due has been asked and answered; then the panel's frame
        const ArtGenPanelView& Frame() {
            _now += seconds(120);
            _model.Update();
            for (int frame = 0; frame < kFrames; ++frame) {
                _session.TickGpu(_now);
            }
            _model.Update();
            return _model.GetView();
        }

        void Run(PoolString command, StringView argument = {}) {
            ASSERT_TRUE(_model.RunCommand(command.ToStringView(), argument));
        }

        const ArtGenPanelView& SignIn(StringView url = kUrl) {
            _model.GetMutableView().gpu.address = String(url);
            _clipboard = Format("  {}\n", kArtGenGpuTestToken);
            Run(EditorCommandIds::kArtGenPasteToken);
            return Frame();
        }

        const ArtGenPanelView& Generate() {
            _model.GetMutableView().run.subject = "a gem";
            _model.Update();
            Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
            return Frame();
        }

        String PickedProvider() {
            const ArtGenPresetView& preset = _model.GetView().preset;
            return preset.providerIndex >= 0 ? preset.providers[preset.providerIndex].label : String();
        }

        void Pick(StringView label) {
            ArtGenPresetView& preset = _model.GetMutableView().preset;
            for (size_t i = 0; i < preset.providers.size(); ++i) {
                if (StringView(preset.providers[i].label) == label) {
                    preset.providerIndex = static_cast<int32_t>(i);
                    Frame();
                    return;
                }
            }
            FAIL() << "no provider row " << String(label).c_str();
        }

        TestTempFolder _folder{"artgen_panel_gpu"};
        std::chrono::steady_clock::time_point _now{std::chrono::hours(1)};
        double _seconds = 100.0;
        ControlService _service;
        ArtGenSession _session;
        ArtGenPanelModel _model;
        FakeArtGenGpuServer* _server = nullptr;
        String _clipboard;
        int _clipboardReads = 0;
    };

    TEST_F(ArtGenPanelGpuTest, SignedOutItOffersTheSignInAndHoldsGenerateWithTheReason) {
        _model.GetMutableView().run.subject = "a gem";

        const ArtGenPanelView& view = Frame();

        EXPECT_EQ(view.service.line, ArtGenServiceLine::Gpu);
        EXPECT_EQ(PickedProvider(), "My GPU machine");
        EXPECT_TRUE(view.gpu.needsSignIn);
        EXPECT_FALSE(view.gpu.signedIn);
        EXPECT_NE(view.gpu.statusText.find("not signed in"), String::npos) << view.gpu.statusText.c_str();
        EXPECT_FALSE(view.run.canGenerate);
        EXPECT_TRUE(view.run.gated);
        EXPECT_NE(view.run.gatedText.find("sign in"), String::npos) << view.run.gatedText.c_str();
        EXPECT_FALSE(view.setup.notInstalled || view.setup.notRunning || view.price.shown);
        EXPECT_TRUE(_server->GetSeen().empty());
    }

    TEST_F(ArtGenPanelGpuTest, PasteTokenSignsInToTheTypedAddressWithTheClipboardsToken) {
        const ArtGenPanelView& view = SignIn();

        EXPECT_TRUE(view.gpu.error.empty()) << view.gpu.error.c_str();
        EXPECT_TRUE(view.gpu.signedIn);
        EXPECT_FALSE(view.gpu.needsSignIn);
        // The fake takes its own token alone, so the pasted line's blank and end were cut
        EXPECT_EQ(view.gpu.statusText, "My GPU machine: online");
        EXPECT_EQ(view.gpu.note, "one order before yours");
        ASSERT_FALSE(_server->GetSeen().empty());
        EXPECT_EQ(_server->GetSeen().front().address, kUrl);
        const auto login = ReadArtGenGpuLogin(User());
        ASSERT_TRUE(login.has_value() && login->has_value());
        EXPECT_EQ((*login)->url, kUrl);
    }

    TEST_F(ArtGenPanelGpuTest, AnAddressAndAClipboardThatCannotSignInSayWhy) {
        _clipboard = String(kArtGenGpuTestToken);
        for (const StringView address : {"http://build.example.org", "https://[::1]:8443", ""}) {
            _model.GetMutableView().gpu.address = String(address);
            Run(EditorCommandIds::kArtGenPasteToken);
            EXPECT_FALSE(Frame().gpu.error.empty()) << String(address).c_str();
        }
        // The clipboard is not read for an address that takes no token
        EXPECT_EQ(_clipboardReads, 0);

        _clipboard.clear();
        _model.GetMutableView().gpu.address = String(kUrl);
        Run(EditorCommandIds::kArtGenPasteToken);
        const ArtGenPanelView& view = Frame();

        EXPECT_NE(view.gpu.error.find("clipboard"), String::npos) << view.gpu.error.c_str();
        EXPECT_FALSE(view.gpu.signedIn);
        EXPECT_TRUE(_server->GetSeen().empty());
    }

    TEST_F(ArtGenPanelGpuTest, AServerThatCannotBeReachedAndARefusedTokenShowOnTheLine) {
        _server->SetOffline(true);
        EXPECT_EQ(SignIn().gpu.statusText, "My GPU machine: the server cannot be reached");
        EXPECT_FALSE(_model.GetView().gpu.notice.empty());

        _server->SetOffline(false);
        _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 401, R"({"detail": "revoked"})");
        _seconds += ArtGenPanelModel::kGpuStatusSeconds;
        const ArtGenPanelView& view = Frame();

        EXPECT_NE(view.gpu.statusText.find("refused the token"), String::npos) << view.gpu.statusText.c_str();
        EXPECT_TRUE(view.gpu.needsSignIn);
        EXPECT_TRUE(view.run.gated);
    }

    TEST_F(ArtGenPanelGpuTest, AnOrderShowsItsPlaceInTheQueueItsProgressAndItsVariants) {
        SignIn();
        ArtGenRunJobKind job(_model);

        const ArtGenPanelView& view = Generate();

        ASSERT_EQ(view.run.state, ArtGenRunState::Queued) << view.run.requestError.c_str();
        EXPECT_EQ(view.run.queuedText, "Queued on My GPU machine, 2 ahead");
        EXPECT_EQ(view.run.noteText, "a video is made");
        EXPECT_TRUE(view.run.singleRunInWork);
        ControlJobReading queued;
        job.Read(queued);
        EXPECT_EQ(queued.text, "Queued on My GPU machine, 2 ahead: a video is made");

        Serve("running");
        Frame();
        EXPECT_EQ(view.run.state, ArtGenRunState::Running);
        EXPECT_EQ(view.run.progressText, "Made on My GPU machine: 40%");
        EXPECT_FLOAT_EQ(view.run.progress, 0.4f);
        const Optional<EditorProgress> progress = _model.ReadProgress();
        ASSERT_TRUE(progress.has_value());
        EXPECT_TRUE(progress->fraction.has_value());

        Serve("done", {{"gem.png", "not a picture, but its bytes", 7}});
        Frame();
        EXPECT_EQ(view.run.state, ArtGenRunState::Done);
        EXPECT_EQ(view.run.doneText, "1 image(s) of \"a gem\"");
        EXPECT_TRUE(view.run.hasImages);
        EXPECT_TRUE(view.run.noteText.empty());
        EXPECT_FALSE(_model.ReadProgress().has_value());
    }

    TEST_F(ArtGenPanelGpuTest, AQueuedOrderBetweenTwoPollsAllocatesNothing) {
        SignIn();
        Generate();
        ASSERT_EQ(_model.GetView().run.state, ArtGenRunState::Queued);
        const auto frame = [this] {
            _session.TickGpu(_now);
            EXPECT_TRUE(_session.GetNextGpuRequestTime().has_value());
            _session.RetryUnsavedSets(_now);
            EXPECT_FALSE(_session.GetNextManifestRetry().has_value());
            _model.Update();
            _model.EndUpdate();
        };
        frame();
        const size_t asked = _server->GetSeen().size();

        ExpectNoAllocations([&frame] {
            for (int i = 0; i < kFrames; ++i) {
                frame();
            }
        });

        EXPECT_EQ(_server->GetSeen().size(), asked);
    }

    TEST_F(ArtGenPanelGpuTest, AnOrderThatFailedSaysTheServersReason) {
        SignIn();
        Generate();

        Serve("failed");
        const ArtGenPanelView& view = Frame();

        EXPECT_EQ(view.run.state, ArtGenRunState::Failed);
        EXPECT_NE(view.run.failedText.find("a video is made"), String::npos) << view.run.failedText.c_str();
    }

    TEST_F(ArtGenPanelGpuTest, AnotherAddressLosesNeitherTheFormNorTheFetchedVariants) {
        SignIn();
        Generate();
        Serve("done", {{"gem.png", "bytes", 7}});
        const ArtGenPanelView& view = Frame();
        ASSERT_EQ(view.run.state, ArtGenRunState::Done);
        const String preset = view.preset.preview;

        Run(EditorCommandIds::kArtGenSignOut);
        Frame();
        EXPECT_TRUE(view.gpu.needsSignIn);
        // The field keeps the address, so it need not be typed again
        EXPECT_EQ(view.gpu.address, kUrl);
        SignIn(kOtherUrl);

        EXPECT_NE(view.gpu.signedInText.find(String(kOtherUrl)), String::npos) << view.gpu.signedInText.c_str();
        EXPECT_EQ(view.run.subject, "a gem");
        EXPECT_EQ(view.preset.preview, preset);
        EXPECT_FALSE(view.preset.dirty);
        ASSERT_EQ(_session.GetRun().variants.size(), 1u);
        EXPECT_TRUE(IsFile(_session.GetRun().variants.front().path));
    }

    TEST_F(ArtGenPanelGpuTest, TheProviderComboMovesTheTargetAndLeavesThePresetAlone) {
        _session.SetLocalServiceAvailable(true);
        _session.SetTarget(ArtGenTarget::Gpu);
        Frame();
        ASSERT_EQ(PickedProvider(), "My GPU machine");

        Pick("ComfyUI");

        EXPECT_EQ(_session.GetTarget(), ArtGenTarget::Service);
        EXPECT_NE(_model.GetView().service.line, ArtGenServiceLine::Gpu);
        EXPECT_FALSE(_model.GetView().gpu.chosen);
        EXPECT_FALSE(_model.GetView().preset.dirty);

        Pick("My GPU machine");

        EXPECT_EQ(_session.GetTarget(), ArtGenTarget::Gpu);
        EXPECT_TRUE(_model.GetView().gpu.chosen);
        EXPECT_FALSE(_model.GetView().preset.dirty);
    }

}  // namespace BECore::Tests
