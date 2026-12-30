#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <Common/ArtGenGpuAnswers.h>
#include <Common/ControlTestSupport.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPictures.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPng.h>
#include <random>

namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://build.example.org";
        constexpr StringView kReady = R"({"machine": {"state": "online"}, "presets": ["sprite"]})";
        constexpr int kFrames = 16;

        String gAcceptedPath;

        std::expected<ArtGenAcceptAnswer, ControlError> FakeAcceptor(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& /*plan*/, SceneNode* /*node*/) {
            gAcceptedPath = variant.path;
            ArtGenAcceptAnswer answer;
            answer.sprite = String(sprite);
            return answer;
        }

    }  // namespace

    class ArtGenGpuSessionTest : public ::testing::Test {
    protected:
        void SetUp() override {
            gAcceptedPath.clear();
            MakeEmptyDirectory(App());
            Start();
            ASSERT_TRUE(_session->SignInGpu(kUrl, TodoSecret(String(kArtGenGpuTestToken))).has_value());
        }

        Path App() const {
            return Path(_folder.PathOf("game"));
        }

        /// A new run of the editor over the same project and user folder, in one that cannot run the generation service
        void Start() {
            _session.reset();
            _service = MakeUnique<ControlService>();
            _session = MakeUnique<ArtGenSession>([this] { return _seconds; });
            auto server = MakeUnique<FakeArtGenGpuServer>();
            _server = server.get();
            _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, String(kReady));
            _server->Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
            Serve("o1", "queued");
            _session->SetAppRoot(App().View());
            _session->RegisterControl(*_service);
            _session->SetAcceptor(&FakeAcceptor);
            _session->SetLocalServiceAvailable(false);
            _session->EnableGpu(std::move(server), Path(_folder.PathOf("user")), Path(__FILE__).Parent().Parent().Parent() / "tools" / "artgen");
        }

        void Serve(StringView id, StringView state, const Vector<ArtGenGpuMadeFile>& files = {}) {
            _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(id), 200, ArtGenGpuOrderAnswer(id, state, files));
            for (size_t n = 0; n < files.size(); ++n) {
                _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath(id, static_cast<uint32_t>(n)), 200, files[n].bytes);
            }
        }

        /// Frames at one moment, until everything that is due has been asked and answered
        void Pump(seconds wait = seconds(60)) {
            _now += wait;
            for (int frame = 0; frame < kFrames; ++frame) {
                _session->TickGpu(_now);
            }
        }

        ControlReply Call(StringView method, StringView params = "{}") {
            ControlReply response;
            _service->Post(MakeRequestText(++_nextId, method, params), [&](const String& reply) { response = ControlReply(StringView(reply.c_str(), reply.size())); });
            _service->Drain();
            _service->EndFrame();
            return response;
        }

        size_t PostsOfOrders() const {
            size_t posts = 0;
            for (const FakeArtGenGpuServer::Seen& seen : _server->GetSeen()) {
                posts += seen.method == ArtGenGpuMethod::Post && StringView(seen.path) == kArtGenGpuOrdersPath ? 1u : 0u;
            }
            return posts;
        }

        ArtGenRunState RunState() const {
            return _session->GetRun().state;
        }

        TestTempFolder _folder{"artgen_gpu_session"};
        std::chrono::steady_clock::time_point _now{std::chrono::hours(1)};
        double _seconds = 100.0;
        UniquePtr<ControlService> _service;
        UniquePtr<ArtGenSession> _session;
        FakeArtGenGpuServer* _server = nullptr;
        int64_t _nextId = 0;
    };

    TEST_F(ArtGenGpuSessionTest, TheFilesAreListedWhileNoServiceReportsThem) {
        ASSERT_NE(_session->FindPreset("sprite"), nullptr);
        ASSERT_TRUE(Call("artgen_poll", R"({"state":"ready","presets":[{"name":"reported","kind":"image"}]})").IsOk());
        Pump();
        EXPECT_EQ(_session->FindPreset("sprite"), nullptr);
        EXPECT_NE(_session->FindPreset("reported"), nullptr);

        _seconds += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        Pump();

        EXPECT_NE(_session->FindPreset("sprite"), nullptr);
        EXPECT_EQ(_session->FindPreset("reported"), nullptr);
    }

    TEST_F(ArtGenGpuSessionTest, ARunForTheGpuMachineNeverReachesTheService) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem","count":2,"provider":"gpu"})").IsOk());

        EXPECT_FALSE(Call("artgen_poll", R"({"state":"ready"})").Result().Find("request").has_value());
        Pump();
        EXPECT_EQ(PostsOfOrders(), 1u);
        EXPECT_EQ(RunState(), ArtGenRunState::Queued);
        EXPECT_EQ(_session->GetRun().target, ArtGenTarget::Gpu);
    }

    TEST_F(ArtGenGpuSessionTest, TheTargetOfARequestThatNamesNoneIsTheChosenOne) {
        _session->SetLocalServiceAvailable(true);
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem"})").IsOk());
        EXPECT_EQ(_session->GetRun().target, ArtGenTarget::Service);
        _session->Cancel();

        _session->SetTarget(ArtGenTarget::Gpu);
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem"})").IsOk());
        EXPECT_EQ(_session->GetRun().target, ArtGenTarget::Gpu);
    }

    TEST_F(ArtGenGpuSessionTest, ARunThatCannotBeOrderedSaysWhyAndSendsNothing) {
        ASSERT_TRUE(_session->SignOutGpu().has_value());

        const ControlReply reply = Call("artgen_generate", R"({"preset":"sprite","subject":"a gem"})");

        EXPECT_EQ(reply.ErrorCode(), "invalid_params");
        EXPECT_NE(reply.ErrorMessage().find("sign in"), String::npos) << reply.ErrorMessage().c_str();
        Pump();
        EXPECT_EQ(PostsOfOrders(), 0u);
        const ControlReply state = Call("artgen_state");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "gpu"), "state"), "signed_out");
        EXPECT_FALSE(_session->IsProviderReady("gpu"));
    }

    TEST_F(ArtGenGpuSessionTest, APresetOfAPaidProviderDoesNotRunOnTheGpuMachine) {
        const ControlReply reply = Call("artgen_generate", R"({"preset":{"preset":1,"provider":"gemini","prompt":"{subject}"},"subject":"a gem","provider":"gpu"})");

        EXPECT_EQ(reply.ErrorCode(), "invalid_params");
        EXPECT_NE(reply.ErrorMessage().find("comfyui"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_F(ArtGenGpuSessionTest, AnOrderShowsItsProgressAndGivesItsPictures) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem","count":2})").IsOk());
        Pump();
        EXPECT_EQ(RunState(), ArtGenRunState::Queued);
        EXPECT_EQ(_session->GetRun().ahead, Optional<int32_t>(2));
        EXPECT_EQ(_session->GetRun().note, "a video is made");

        Serve("o1", "running");
        Pump();
        EXPECT_EQ(RunState(), ArtGenRunState::Running);
        EXPECT_FLOAT_EQ(_session->GetRun().GetFraction(), 0.4f);

        Serve("o1", "done", {{"gem_5.png", "first picture", 5}, {"gem_6.png", "second picture", 6}});
        Pump();
        EXPECT_EQ(RunState(), ArtGenRunState::Done);
        ASSERT_EQ(_session->GetRun().variants.size(), 2u);
        EXPECT_TRUE(GetFileInfo(_session->GetRun().variants[0].path).has_value());

        const ControlReply state = Call("artgen_state");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "run"), "target"), "gpu");
        EXPECT_EQ(StringOf(MemberOf(MemberOf(state.Result(), "gpu"), "order"), "phase"), "Done");
        EXPECT_EQ(state.Text().find(kArtGenGpuTestToken), StringView::npos);

        ASSERT_TRUE(Call("artgen_accept", R"({"seed":6,"sprite":"gem"})").IsOk());
        EXPECT_EQ(gAcceptedPath, _session->GetRun().variants[1].path);
    }

    TEST_F(ArtGenGpuSessionTest, AnOrdersFileWithTheSeedOfAKeptVariantTakesItsPlace) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem","count":2})").IsOk());
        Pump();
        Serve("o1", "done", {{"gem_5.png", "first picture", 5}, {"gem_6.png", "second picture", 6}});
        Pump();
        ASSERT_EQ(_session->GetRun().variants.size(), 2u);

        _server->Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o2"})");
        Serve("o2", "done", {{"gem_5_again.png", "third picture", 5}});
        ASSERT_TRUE(_session->Request("sprite", "a gem", 1, Optional<int64_t>(5), true).has_value());
        Pump();
        Pump();

        const ArtGenRun& run = _session->GetRun();
        ASSERT_EQ(RunState(), ArtGenRunState::Done);
        ASSERT_EQ(run.variants.size(), 2u);
        EXPECT_EQ(run.keptVariants, 1);
        EXPECT_EQ(run.variants[0].seed, 6);
        EXPECT_EQ(run.variants[1].seed, 5);
        EXPECT_NE(run.variants[1].path.find("gem_5_again"), String::npos) << run.variants[1].path.c_str();
    }

    TEST_F(ArtGenGpuSessionTest, CancelAsksTheServerAndTheRunEndsByItsWord) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem"})").IsOk());
        Pump();
        _server->Answer(ArtGenGpuMethod::Post, ArtGenGpuCancelPath("o1"), 200, "{}");

        ASSERT_TRUE(Call("artgen_cancel").IsOk());
        EXPECT_TRUE(_session->GetRun().cancelRequested);
        Serve("o1", "canceled");
        Pump();

        EXPECT_EQ(RunState(), ArtGenRunState::Cancelled);
        EXPECT_FALSE(_session->IsBusy());
    }

    TEST_F(ArtGenGpuSessionTest, AnOrderTheClientTookIsNotTakenAgainByTheInbox) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem"})").IsOk());
        Pump();
        Serve("o1", "done", {{"gem_5.png", "first picture", 5}});
        Pump();
        ASSERT_EQ(RunState(), ArtGenRunState::Done);
        // What the person threw away stays away
        ASSERT_TRUE(RemoveTree(ArtGenGpuOutputFolder(App(), "o1").View()).has_value());

        Start();
        auto transport = MakeUnique<FakeArtGenGpuServer>();
        FakeArtGenGpuServer& reader = *transport;
        reader.Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, R"({"orders": [{"id": "o1", "key": "k", "app": "game", "state": "done"}]})");
        _session->EnableArtInboxServer(std::move(transport), Path(_folder.PathOf("user")));
        for (int frame = 0; frame < kFrames; ++frame) {
            _session->TickArtInbox(_now);
        }

        ASSERT_EQ(reader.GetSeen().size(), 1u);
        EXPECT_EQ(StringView(reader.GetSeen()[0].path), kArtGenGpuOrdersPath);
    }

    TEST_F(ArtGenGpuSessionTest, AnOrderThatFailedIsNotNotedAsTaken) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem"})").IsOk());
        Pump();
        Serve("o1", "failed");
        Pump();

        ASSERT_EQ(RunState(), ArtGenRunState::Failed);
        EXPECT_FALSE(_session->GetInbox().State().IsFetched("o1"));
    }

    TEST_F(ArtGenGpuSessionTest, ARestartTakesTheOrderUpAgainAndDoesNotSendItTwice) {
        ASSERT_TRUE(Call("artgen_generate", R"({"preset":"sprite","subject":"a gem","count":2})").IsOk());
        Pump();

        Start();
        EXPECT_TRUE(_session->IsRunInWork());
        EXPECT_EQ(_session->GetRun().subject, "a gem");
        EXPECT_EQ(_session->GetRun().count, 2);
        Serve("o1", "done", {{"gem_5.png", "first picture", 5}});
        Pump();

        EXPECT_EQ(PostsOfOrders(), 0u);
        EXPECT_EQ(RunState(), ArtGenRunState::Done);
        EXPECT_EQ(_session->GetRun().variants.size(), 1u);

        // The pictures of an order that ended are shown after the next start too
        Start();
        EXPECT_EQ(RunState(), ArtGenRunState::Done);
        EXPECT_EQ(_session->GetRun().variants.size(), 1u);
    }

    TEST_F(ArtGenGpuSessionTest, ASetSendsOneOrderAJobAndKeepsTheFilesInItsFolder) {
        _server->AnswerOnce(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
        _server->AnswerOnce(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o2"})");
        Serve("o1", "done", {{"gem_5.png", "first picture", 5}});
        Serve("o2", "done", {{"coin_5.png", "second picture", 5}});

        ASSERT_TRUE(Call("artgen_enqueue", R"({"preset":"sprite","subjects":[{"name":"gem","subject":"a gem"},{"name":"coin","subject":"a coin"}],"count":1,"seed":5,"set":"things"})").IsOk());
        Pump();
        Pump();

        EXPECT_EQ(PostsOfOrders(), 2u);
        const ControlReply set = Call("artgen_set", R"({"set":"things"})");
        EXPECT_EQ(StringOf(set.Result(), "target"), "gpu");
        EXPECT_EQ(StringOf(set.Result(), "state"), "Complete");
        const Path folder = App() / "artgen" / "out" / "things";
        EXPECT_TRUE(GetFileInfo((folder / "gem" / "gem_5.png").View()).has_value());
        EXPECT_TRUE(GetFileInfo((folder / "coin" / "coin_5.png").View()).has_value());
        const ArtGenSet* made = _session->FindSet("things");
        ASSERT_NE(made, nullptr);
        for (const ArtGenSetJob& job : made->jobs) {
            EXPECT_EQ(job.state, ArtGenSetJobState::Done) << job.name.c_str();
            EXPECT_EQ(job.variants.size(), 1u) << job.name.c_str();
        }
    }

    TEST_F(ArtGenGpuSessionTest, TheJobsOfASetShareTheirShrunkReference) {
        constexpr uint32_t kSide = 600;
        std::mt19937 random(3);
        Vector<uint8_t> pixels(size_t{kSide} * kSide);
        for (uint8_t& value : pixels) {
            value = static_cast<uint8_t>(random() & 0xFF);
        }
        const Vector<uint8_t> png = EncodeArtGenOrderPng(kSide, kSide, 1, pixels);
        MakeDirectory(App() / "art");
        WriteFile(App() / "art" / "big.png", StringView(reinterpret_cast<const char*>(png.data()), png.size()));
        _server->AnswerOnce(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
        _server->AnswerOnce(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o2"})");
        Serve("o1", "done", {{"gem_5.png", "first picture", 5}});
        Serve("o2", "done", {{"coin_5.png", "second picture", 5}});

        ASSERT_TRUE(Call("artgen_enqueue", R"({"preset":"sprite","subjects":"a gem\na coin","count":1,"seed":5,"set":"things","reference":{"mode":"init","image":"art/big.png"}})").IsOk());
        Pump();
        Pump();

        ASSERT_EQ(PostsOfOrders(), 2u);
        const ArtGenOrderPictureCache* cache = _session->GetGpuPictureCache();
        ASSERT_NE(cache, nullptr);
        EXPECT_EQ(cache->GetDecodes(), 1u);
        EXPECT_EQ(cache->GetEncodes(), 1u);
    }

    TEST_F(ArtGenGpuSessionTest, ASetsOrderOutlivesARestart) {
        ASSERT_TRUE(Call("artgen_enqueue", R"({"preset":"sprite","subjects":[{"name":"gem","subject":"a gem"}],"count":1,"set":"things"})").IsOk());
        Pump();

        Start();
        EXPECT_EQ(_session->GetRun().setName, "things");
        Serve("o1", "done", {{"gem_5.png", "first picture", 5}});
        Pump();

        EXPECT_EQ(PostsOfOrders(), 0u);
        const ArtGenSet* made = _session->FindSet("things");
        ASSERT_NE(made, nullptr);
        ASSERT_EQ(made->jobs.size(), 1u);
        EXPECT_EQ(made->jobs[0].state, ArtGenSetJobState::Done);
        EXPECT_EQ(made->jobs[0].variants.size(), 1u);
    }

    TEST_F(ArtGenGpuSessionTest, AJobWhoseOrderCannotBeWrittenFailsAndTheQueueGoesOn) {
        ASSERT_TRUE(Call("artgen_enqueue", R"({"preset":"no_such_preset","subjects":"a gem\na coin","set":"things","provider":"gpu"})").IsOk());
        Pump();

        const ArtGenSet* made = _session->FindSet("things");
        ASSERT_NE(made, nullptr);
        for (const ArtGenSetJob& job : made->jobs) {
            EXPECT_EQ(job.state, ArtGenSetJobState::Failed) << job.name.c_str();
            EXPECT_FALSE(job.error.empty());
        }
        EXPECT_EQ(PostsOfOrders(), 0u);
        EXPECT_FALSE(_session->IsBusy());
    }

}  // namespace BECore::Tests
