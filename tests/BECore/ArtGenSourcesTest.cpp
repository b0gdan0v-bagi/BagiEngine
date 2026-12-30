#include <BECore/File/File.h>
#include <Common/ArtGenGpuAnswers.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuLogin.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuReplyRules.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/ArtGen/Sources/ArtGenSources.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://build.example.org";
        constexpr StringView kProviders = R"({"state":"ready","providers":[
            {"name":"comfyui","title":"ComfyUI","state":"ready","capabilities":{"kinds":["image","audio"]}},
            {"name":"gemini","title":"Gemini","state":"no_key","reason":"set the key","capabilities":{"kinds":["image"]}}]})";

        String StatusAnswer(StringView machine) {
            return Format(R"({{"machine": {{"state": "{}", "note": "a note"}}, "presets": ["sprite", "model", "unknown"]}})", machine);
        }

        class ArtGenSourcesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ASSERT_TRUE(CreateDirectories(Project().View()).has_value());
                Start(true);
            }

            Path Project() const {
                return Path(_folder.PathOf("project"));
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            /// A new run of the editor over the same project and user folder; without a user folder there is no "My GPU machine"
            void Start(bool bridge, bool gpu = true) {
                _session.reset();
                _session = MakeUnique<ArtGenSession>([this] { return _seconds; });
                _session->SetAppRoot(Project().View());
                _session->SetLocalServiceAvailable(bridge);
                _server = nullptr;
                _list = nullptr;
                if (!gpu) {
                    return;
                }
                auto server = MakeUnique<FakeArtGenGpuServer>();
                _server = server.get();
                _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, StatusAnswer("online"));
                _session->EnableGpu(std::move(server), User(), Path(__FILE__).Parent().Parent().Parent() / "tools" / "artgen");
                auto list = MakeUnique<FakeArtGenGpuServer>();
                _list = list.get();
                _list->Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, R"({"orders": [{"id": "a", "state": "queued"}, {"id": "b", "state": "running"}, {"id": "c", "state": "failed"}]})");
                _session->EnableArtInboxServer(std::move(list), User());
            }

            void SignIn(StringView token = kArtGenGpuTestToken) {
                ASSERT_TRUE(_session->SignInGpu(kUrl, TodoSecret(String(token))).has_value());
            }

            void Pump() {
                constexpr int kFrames = 16;
                _now += seconds(60);
                for (int frame = 0; frame < kFrames; ++frame) {
                    _session->TickGpu(_now);
                    _session->TickArtInbox(_now);
                }
            }

            void Poll(StringView params) {
                ASSERT_TRUE(_session->HandlePoll(JsonDoc(params)).has_value());
            }

            ArtGenSourcesAnswer Sources(StringView params = "{}") {
                auto answer = _session->HandleSources(JsonDoc(params));
                EXPECT_TRUE(answer.has_value()) << (answer ? "" : answer.error().message.c_str());
                return answer ? std::move(*answer) : ArtGenSourcesAnswer{};
            }

            /// Asks, lets the replies come and reads again
            ArtGenSourceAnswer Asked(StringView id) {
                Sources();
                Pump();
                return Row(id);
            }

            ArtGenSourceAnswer Row(StringView id) const {
                const ArtGenSourcesAnswer answer = _session->BuildSources();
                for (const ArtGenSourceAnswer& source : answer.sources) {
                    if (StringView(source.id) == id) {
                        return source;
                    }
                }
                ADD_FAILURE() << "no source " << String(id).c_str();
                return {};
            }

            String SetTargetError(StringView word) {
                const auto answer = _session->HandleSources(JsonDoc(StringView(Format(R"({{"target":"{}"}})", word))));
                return answer ? String() : answer.error().code;
            }

            TestTempFolder _folder{"artgen_sources"};
            std::chrono::steady_clock::time_point _now{std::chrono::hours(1)};
            double _seconds = 100.0;
            UniquePtr<ArtGenSession> _session;
            FakeArtGenGpuServer* _server = nullptr;
            FakeArtGenGpuServer* _list = nullptr;
        };

    }  // namespace

    TEST_F(ArtGenSourcesTest, AnEditorWithNoBridgeAndNoUserFolderHasOnlyTheCi) {
        Start(false, false);

        const ArtGenSourcesAnswer answer = Sources();

        ASSERT_EQ(answer.sources.size(), 4u);
        EXPECT_EQ(answer.target, "comfyui");
        const char* ids[] = {"comfyui", "gpu", "ci", "gemini"};
        const char* states[] = {"unavailable", "unavailable", "web", "unavailable"};
        for (size_t i = 0; i < 4; ++i) {
            EXPECT_EQ(answer.sources[i].id, ids[i]);
            EXPECT_EQ(answer.sources[i].state, states[i]) << ids[i];
            EXPECT_FALSE(answer.sources[i].canBeDefault) << ids[i];
        }
        EXPECT_EQ(answer.sources[2].kinds.size(), 3u);
        EXPECT_FALSE(answer.sources[2].answers.has_value());
        EXPECT_FALSE(answer.sources[2].queue.has_value());
    }

    TEST_F(ArtGenSourcesTest, TheServiceIsWaitedForUntilItPolls) {
        EXPECT_EQ(Row("comfyui").state, "not_connected");
        EXPECT_EQ(Row("gemini").state, "not_connected");
        EXPECT_EQ(Row("comfyui").answers, Optional<bool>(false));
        EXPECT_TRUE(Row("comfyui").canBeDefault);
    }

    TEST_F(ArtGenSourcesTest, APolledServiceSaysWhatItsProvidersDo) {
        Poll(R"({"state":"not_running","reason":"ComfyUI is down"})");
        EXPECT_EQ(Row("comfyui").state, "not_running");
        EXPECT_NE(Require(Row("comfyui").reason).find("ComfyUI is down"), String::npos);
        EXPECT_EQ(Row("gemini").state, "unavailable");

        Poll(kProviders);
        EXPECT_EQ(Row("comfyui").state, "ready");
        EXPECT_EQ(Row("comfyui").kinds, (Vector<String>{String("image"), String("audio")}));
        EXPECT_EQ(Row("gemini").state, "no_key");
        EXPECT_EQ(Row("gemini").reason, Optional<String>(String("set the key")));
        EXPECT_EQ(Row("gemini").answers, Optional<bool>(true));
        EXPECT_FALSE(Row("gemini").canBeDefault);
    }

    TEST_F(ArtGenSourcesTest, TheQueueOfThisComputerCountsItsRunAndItsWaitingJobs) {
        ASSERT_TRUE(_session->HandleEnqueue(JsonDoc(R"({"preset":"sprite","subjects":["a gem","a coin","a key"]})")).has_value());
        EXPECT_EQ(Row("comfyui").queue, Optional<int32_t>(3));
        EXPECT_EQ(Row("gemini").queue, Optional<int32_t>(0));

        Poll(R"({"state":"ready","presets":[{"name":"sprite","kind":"image"}]})");
        ASSERT_FALSE(_session->GetRun().setName.empty());
        EXPECT_EQ(Row("comfyui").queue, Optional<int32_t>(3));
    }

    TEST_F(ArtGenSourcesTest, TheGpuMachineSaysWhatItHeardOfIt) {
        EXPECT_EQ(Row("gpu").state, "signed_out");
        EXPECT_FALSE(Row("gpu").answers.has_value());
        EXPECT_TRUE(Row("gpu").canBeDefault);

        SignIn();
        EXPECT_EQ(Row("gpu").state, "checking");
        EXPECT_FALSE(Row("gpu").answers.has_value());

        const ArtGenSourceAnswer online = Asked("gpu");
        EXPECT_EQ(online.state, "ready");
        EXPECT_EQ(online.answers, Optional<bool>(true));
        // Of the presets the server names, the engine knows `sprite` and `model`
        EXPECT_EQ(online.kinds, (Vector<String>{String("image"), String("model")}));
        EXPECT_EQ(online.queue, Optional<int32_t>(2));

        _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, StatusAnswer("busy"));
        EXPECT_EQ(Asked("gpu").state, "busy");
        _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, StatusAnswer("offline"));
        EXPECT_EQ(Asked("gpu").state, "off");

        _server->SetOffline(true);
        const ArtGenSourceAnswer offline = Asked("gpu");
        EXPECT_EQ(offline.state, "offline");
        EXPECT_EQ(offline.answers, Optional<bool>(false));
        EXPECT_FALSE(offline.queue.has_value());
    }

    TEST_F(ArtGenSourcesTest, AServerThatTakesNoOrdersStillAnswers) {
        _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 404, "{}");
        SignIn();

        const ArtGenSourceAnswer gpu = Asked("gpu");

        EXPECT_EQ(gpu.state, "no_orders");
        EXPECT_EQ(gpu.answers, Optional<bool>(true));
        EXPECT_EQ(gpu.reason, Optional<String>(String(kArtGenGpuNoOrdersText)));
    }

    TEST_F(ArtGenSourcesTest, ASignInThatDoesNotReadSaysWhyAndWhereToSignIn) {
        ASSERT_TRUE(CreateDirectories(User().View()).has_value());
        WriteFile(User() / kArtGenGpuLoginFile, "not json");
        Start(true);

        const ArtGenSourceAnswer gpu = Asked("gpu");

        EXPECT_EQ(gpu.state, "signed_out");
        const String reason = gpu.reason.value_or(String());
        EXPECT_NE(reason.find(": sign in to My GPU machine in the Generate panel"), String::npos) << reason.c_str();
    }

    TEST_F(ArtGenSourcesTest, ARefusedTokenIsSignedOut) {
        SignIn("not-the-token");

        const ArtGenSourceAnswer gpu = Asked("gpu");

        EXPECT_EQ(gpu.state, "signed_out");
        EXPECT_FALSE(gpu.answers.has_value());
        EXPECT_FALSE(gpu.queue.has_value());
    }

    TEST_F(ArtGenSourcesTest, TheDefaultIsSetAndKeptForTheNextRunOfTheEditor) {
        EXPECT_EQ(Sources(R"({"target":"gpu"})").target, "gpu");
        for (const char* word : {"ci", "gemini", "cloud"}) {
            EXPECT_EQ(SetTargetError(word), "invalid_params") << word;
        }

        Start(true);
        EXPECT_EQ(Sources().target, "gpu");
        EXPECT_EQ(Sources(R"({"target":"comfyui"})").target, "comfyui");

        Start(true);
        EXPECT_EQ(Sources().target, "comfyui");
        // With no bridge the kept choice of this computer is not one, and the file stays
        Start(false);
        EXPECT_EQ(Sources().target, "gpu");
        EXPECT_EQ(SetTargetError("comfyui"), "invalid_params");
        Start(true);
        EXPECT_EQ(Sources().target, "comfyui");
    }

    TEST_F(ArtGenSourcesTest, AFileThatDoesNotReadIsNoChoice) {
        ASSERT_TRUE(CreateDirectories(User().View()).has_value());
        ASSERT_TRUE(WriteFileAtomically((User() / kArtGenTargetFile).View(), StringView("not json")).has_value());
        EXPECT_FALSE(ReadArtGenTarget(User()).has_value());

        Start(true);

        EXPECT_EQ(Sources().target, "comfyui");
    }

    TEST_F(ArtGenSourcesTest, AnEditorWithNoUserFolderRefusesTheGpuMachine) {
        Start(true, false);

        EXPECT_EQ(SetTargetError("gpu"), "invalid_params");
    }

}  // namespace BECore::Tests
