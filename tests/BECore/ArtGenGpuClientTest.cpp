#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/Sha256.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://build.example.org";
        constexpr StringView kStatusReady = R"({"machine": {"state": "busy", "note": "a video is made"}, "presets": ["sprite"]})";
        constexpr StringView kOrderId = "o1";
        constexpr StringView kContext = R"({"job":"barrel"})";

        struct MadeFile {
            uint32_t n = 0;
            String name;
            String bytes;
            /// None: the file has no record
            Optional<int64_t> seed;
        };

        String DigestOf(StringView bytes) {
            String text;
            for (const uint8_t byte : Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()))) {
                text += Format("{:02x}", byte);
            }
            return text;
        }

        /// The answer of `GET /orders/{id}`
        String OrderAnswer(StringView state, const Vector<MadeFile>& files = {}, StringView note = {}) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("id", kOrderId);
            writer.Member("state", state);
            writer.Member("ahead", 2);
            writer.Member("percent", 40);
            writer.Member("note", note);
            writer.Key("files");
            writer.BeginArray();
            for (const MadeFile& file : files) {
                writer.BeginObject();
                writer.Member("n", file.n);
                writer.Member("artifact", StringView("art"));
                writer.Member("name", StringView(file.name));
                writer.Member("size", file.bytes.size());
                writer.Member("sha256", StringView(DigestOf(file.bytes)));
                if (file.seed) {
                    writer.Key("provenance");
                    writer.BeginObject();
                    writer.Member("seed", *file.seed);
                    writer.EndObject();
                }
                writer.EndObject();
            }
            writer.EndArray();
            writer.EndObject();
            return text;
        }

        class ArtGenGpuClientTest : public ::testing::Test {
        protected:
            void SetUp() override {
                Start();
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            Path Project(const char* name = "project") const {
                return Path(_folder.PathOf(name));
            }

            Path Output(StringView name) const {
                return ArtGenGpuOutputFolder(Project(), kOrderId) / name;
            }

            static ArtGenGpuLogin Login(StringView url = kUrl) {
                ArtGenGpuLogin login;
                login.url = String(url);
                login.token = TodoSecret(String(kArtGenGpuTestToken));
                return login;
            }

            /// A new run of the editor over the same folders
            void Start() {
                _client.reset();
                auto server = MakeUnique<FakeArtGenGpuServer>();
                _server = server.get();
                _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, String(kStatusReady));
                _server->Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
                _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("queued"));
                _server->Answer(ArtGenGpuMethod::Post, ArtGenGpuCancelPath(kOrderId), 200, "{}");
                _client = MakeUnique<ArtGenGpuClient>(std::move(server), User());
                _client->SetLogin(Login());
                _client->SetProject(Project());
            }

            void Submit() {
                const auto submitted = _client->Submit({"game", "sprite", 2, "artgen-order: 1\n{}\n", String(kContext)});
                ASSERT_TRUE(submitted.has_value()) << submitted.error().c_str();
            }

            /// Frames at one moment, until everything that is due has been asked and answered
            void Pump() {
                constexpr int kFrames = 12;
                for (int frame = 0; frame < kFrames; ++frame) {
                    _client->Tick(_now);
                }
            }

            void PumpAfter(seconds wait) {
                _now += wait;
                Pump();
            }

            void Serve(const Vector<MadeFile>& files) {
                _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("done", files));
                for (const MadeFile& file : files) {
                    _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath(kOrderId, file.n), 200, file.bytes);
                }
            }

            size_t CountSeen(ArtGenGpuMethod method, StringView path) const {
                size_t count = 0;
                for (const FakeArtGenGpuServer::Seen& seen : _server->GetSeen()) {
                    count += seen.method == method && seen.path == path ? 1 : 0;
                }
                return count;
            }

            size_t Posts() const {
                return CountSeen(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath);
            }

            size_t Polls() const {
                return CountSeen(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId));
            }

            /// The body of the last `POST /orders`
            String LastPost() const {
                String body;
                for (const FakeArtGenGpuServer::Seen& seen : _server->GetSeen()) {
                    if (seen.method == ArtGenGpuMethod::Post && seen.path == kArtGenGpuOrdersPath) {
                        body = seen.body;
                    }
                }
                return body;
            }

            const ArtGenGpuOrderView& Order() const {
                return _client->GetOrder();
            }

            static String TextOf(const Path& file) {
                return ReadTextFile(file.View()).value_or(String("(no file)"));
            }

            TestTempFolder _folder{"artgen_gpu_client"};
            FakeArtGenGpuServer* _server = nullptr;
            UniquePtr<ArtGenGpuClient> _client;
            ArtGenGpuClock::time_point _now = ArtGenGpuClock::time_point(std::chrono::hours(1));
        };

    }  // namespace

    TEST_F(ArtGenGpuClientTest, AnOrderIsPostedFollowedAndItsFilesTaken) {
        Submit();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Sending);
        Pump();
        EXPECT_EQ(_client->GetMachine(), ArtGenGpuMachine::Busy);
        EXPECT_EQ(_client->GetMachineNote(), "a video is made");
        EXPECT_EQ(Posts(), 1u);
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Queued);
        EXPECT_EQ(Order().ahead, Optional<int32_t>(2));
        EXPECT_EQ(Polls(), 1u);

        PumpAfter(kArtGenGpuPollInterval - seconds(1));
        EXPECT_EQ(Polls(), 1u);
        _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("running"));
        PumpAfter(seconds(1));
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Running);
        EXPECT_EQ(Order().percent, Optional<int32_t>(40));

        Serve({{1, "barrel_7.png", "first", 7}, {2, "barrel_8.png", "second", 8}});
        PumpAfter(kArtGenGpuPollInterval);
        ASSERT_EQ(Order().phase, ArtGenGpuPhase::Done) << Order().error.c_str();
        ASSERT_EQ(Order().variants.size(), 2u);
        EXPECT_EQ(Order().variants[1].seed, 8);
        EXPECT_EQ(Order().variants[1].kind, "image");
        EXPECT_EQ(TextOf(Path(Order().variants[1].path)), "second");
        EXPECT_EQ(Path(Order().variants[0].path), Output("barrel_7.png"));
        EXPECT_EQ(TextOf(Output("barrel_7.artgen.json")), "{\n  \"seed\": 7\n}\n");
        EXPECT_EQ(Order().context, kContext);
        EXPECT_FALSE(_client->GetNextRequestTime().has_value());
    }

    TEST_F(ArtGenGpuClientTest, WithNoOrderTheMachineIsLookedAtOnlyWhenAsked) {
        Pump();
        PumpAfter(kArtGenGpuMaxRetry);
        EXPECT_TRUE(_server->GetSeen().empty());

        _client->RefreshStatus();
        Pump();
        EXPECT_EQ(_server->GetSeen().size(), 1u);
        EXPECT_EQ(_client->GetMachine(), ArtGenGpuMachine::Busy);
        EXPECT_EQ(_client->GetPresets().size(), 1u);
    }

    TEST_F(ArtGenGpuClientTest, AModelRunGivesTheModelsAndNotTheirPictures) {
        Submit();
        Serve({{1, "crate_5.png", "picture", 5}, {2, "crate_5.glb", "model", 5}, {3, "crate_5.raw.glb", "raw", 5}, {4, "crate_6.glb", "unknown", {}}});
        Pump();
        ASSERT_EQ(Order().phase, ArtGenGpuPhase::Done) << Order().error.c_str();
        ASSERT_EQ(Order().variants.size(), 1u);
        EXPECT_EQ(Order().variants[0].kind, "model");
        EXPECT_EQ(Order().skippedFiles, 1u);  // the model with no record
        EXPECT_EQ(CountSeen(ArtGenGpuMethod::Get, ArtGenGpuFilePath(kOrderId, 1)), 0u);
        EXPECT_FALSE(GetFileInfo(Output("crate_5.png").View()).has_value());
    }

    TEST_F(ArtGenGpuClientTest, AFileThatIsNotTheOnePromisedIsAskedAgainAndThenLeftOut) {
        Submit();
        Serve({{1, "a_1.png", "good", 1}, {2, "a_2.png", "promised", 2}});
        _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath(kOrderId, 2), 200, "tampered");
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Fetching);
        for (uint32_t attempt = 1; attempt < kArtGenGpuFileAttempts; ++attempt) {
            PumpAfter(kArtGenGpuMaxRetry);
        }
        ASSERT_EQ(Order().phase, ArtGenGpuPhase::Done) << Order().error.c_str();
        EXPECT_EQ(CountSeen(ArtGenGpuMethod::Get, ArtGenGpuFilePath(kOrderId, 2)), static_cast<size_t>(kArtGenGpuFileAttempts));
        EXPECT_EQ(Order().variants.size(), 1u);
        EXPECT_EQ(Order().skippedFiles, 1u);
        EXPECT_FALSE(GetFileInfo(Output("a_2.png").View()).has_value());
    }

    TEST_F(ArtGenGpuClientTest, AFileThatIsThereAlreadyIsNotFetchedAgain) {
        ASSERT_TRUE(CreateDirectories(ArtGenGpuOutputFolder(Project(), kOrderId).View()).has_value());
        ASSERT_TRUE(WriteFileAtomically(Output("a_1.png").View(), StringView("first")).has_value());
        Submit();
        Serve({{1, "a_1.png", "first", 1}});
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Done);
        EXPECT_EQ(Order().variants.size(), 1u);
        EXPECT_EQ(CountSeen(ArtGenGpuMethod::Get, ArtGenGpuFilePath(kOrderId, 1)), 0u);
        EXPECT_TRUE(GetFileInfo(Output("a_1.artgen.json").View()).has_value());
    }

    TEST_F(ArtGenGpuClientTest, AServerOutOfReachKeepsTheOrderAndIsAskedLessAndLessOften) {
        Submit();
        Pump();
        _server->SetOffline(true);
        PumpAfter(kArtGenGpuPollInterval);
        EXPECT_EQ(_client->GetLink(), ArtGenGpuLink::Offline);
        EXPECT_FALSE(_client->GetNotice().empty());
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Queued);
        const size_t asked = Polls();

        PumpAfter(kArtGenGpuFirstRetry - seconds(1));
        EXPECT_EQ(Polls(), asked);
        PumpAfter(seconds(1));
        EXPECT_EQ(Polls(), asked + 1);
        PumpAfter(kArtGenGpuFirstRetry);
        EXPECT_EQ(Polls(), asked + 1);

        _server->SetOffline(false);
        _server->AnswerOnce(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 502, "<html>Bad Gateway</html>");
        PumpAfter(kArtGenGpuMaxRetry);
        EXPECT_EQ(_client->GetNotice(), "the server answered HTTP 502; trying again");
        PumpAfter(kArtGenGpuMaxRetry);
        EXPECT_EQ(_client->GetLink(), ArtGenGpuLink::Ok);
        EXPECT_TRUE(_client->GetNotice().empty());
    }

    TEST_F(ArtGenGpuClientTest, ALostAnswerOfThePostIsAskedAgainWithTheSameKey) {
        Submit();
        _client->Tick(_now);  // the status
        _server->SetOffline(true);
        _client->Tick(_now);  // the post, whose answer is lost
        _client->Tick(_now);
        const String first = LastPost();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Sending);

        _server->SetOffline(false);
        PumpAfter(kArtGenGpuFirstRetry);
        EXPECT_EQ(Posts(), 2u);
        EXPECT_EQ(LastPost(), first);
        EXPECT_EQ(Order().id, kOrderId);
    }

    TEST_F(ArtGenGpuClientTest, ARefusedTokenKeepsTheOrderUntilTheNextSignIn) {
        Submit();
        Pump();
        _server->AnswerOnce(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 401, R"({"detail": "revoked"})");
        PumpAfter(kArtGenGpuPollInterval);
        EXPECT_EQ(_client->GetLink(), ArtGenGpuLink::SignIn);
        const size_t asked = Polls();
        PumpAfter(kArtGenGpuMaxRetry);
        EXPECT_EQ(Polls(), asked);

        _client->SetLogin(Login("https://other.example.org"));
        Pump();
        EXPECT_EQ(Polls(), asked) << "an id means nothing to another server";
        EXPECT_FALSE(_client->GetNotice().empty());

        _client->SetLogin(Login());
        Pump();
        EXPECT_EQ(Polls(), asked + 1);
        EXPECT_EQ(Posts(), 1u);
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Queued);
    }

    TEST_F(ArtGenGpuClientTest, ARefusalOfTheServerEndsTheOrderWithItsWords) {
        _server->AnswerOnce(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 429, R"({"detail": "one order at a time"})");
        Submit();
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Failed);
        EXPECT_EQ(Order().error, "the server refused the order: one order at a time");

        _server->AnswerOnce(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 404, R"({"detail": "Not Found"})");
        Submit();
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Failed);
        EXPECT_EQ(_client->GetLink(), ArtGenGpuLink::NoOrders);
        EXPECT_EQ(Order().error, "the server takes no art orders yet");
        EXPECT_EQ(Posts(), 1u);

        Submit();
        _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("failed", {}, "out of video memory"));
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Failed);
        EXPECT_EQ(Order().error, "out of video memory");
    }

    TEST_F(ArtGenGpuClientTest, ACancelReachesTheServerOnlyForAnOrderThatLeft) {
        Submit();
        _client->Cancel();
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Canceled);
        EXPECT_TRUE(_server->GetSeen().empty());

        Submit();
        Pump();
        _client->Cancel();
        EXPECT_TRUE(Order().cancelRequested);
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Canceled);
        EXPECT_EQ(CountSeen(ArtGenGpuMethod::Post, ArtGenGpuCancelPath(kOrderId)), 1u);
    }

    TEST_F(ArtGenGpuClientTest, ASecondCancelDoesNotWaitForAServerOutOfReach) {
        Submit();
        Pump();
        _server->SetOffline(true);
        _client->Cancel();
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Queued);
        EXPECT_TRUE(Order().cancelRequested);
        _client->Cancel();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Canceled);
        EXPECT_EQ(Order().error, "the server was not told of the cancel");
    }

    TEST_F(ArtGenGpuClientTest, ARestartFollowsTheOpenOrderWithoutSendingItAgain) {
        Submit();
        Pump();
        Start();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Queued);
        EXPECT_EQ(Order().context, kContext);
        EXPECT_FALSE(_client->Submit({"game", "sprite", 1, "artgen-order: 1\n{}\n", {}}).has_value());
        Serve({{1, "a_1.png", "first", 1}});
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Done);
        EXPECT_EQ(Posts(), 0u);
    }

    TEST_F(ArtGenGpuClientTest, ARestartSendsAnOrderWithNoAnswerAgainUnderItsKey) {
        Submit();
        _client->Tick(_now);
        _server->Hold(true);
        _client->Tick(_now);  // the post is on its way when the editor closes
        const String first = LastPost();
        Start();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Sending);
        Pump();
        EXPECT_EQ(LastPost(), first);
        EXPECT_EQ(Order().id, kOrderId);
    }

    TEST_F(ArtGenGpuClientTest, ARestartShowsTheLastFinishedOrder) {
        Submit();
        Serve({{1, "a_1.png", "first", 1}, {2, "a_2.png", "second", 2}});
        Pump();
        ASSERT_EQ(Order().phase, ArtGenGpuPhase::Done);
        ASSERT_TRUE(RemoveFile(Output("a_1.png").View()).has_value());

        Start();
        Pump();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Done);
        ASSERT_EQ(Order().variants.size(), 1u);
        EXPECT_EQ(Order().variants[0].seed, 2);
        EXPECT_EQ(Order().context, kContext);
        EXPECT_TRUE(_server->GetSeen().empty());
    }

    TEST_F(ArtGenGpuClientTest, EachProjectKeepsItsOwnOrder) {
        Submit();
        Pump();
        _client->SetProject(Project("other"));
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::None);
        Submit();
        _client->Cancel();

        _client->SetProject(Project());
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Queued);
        EXPECT_EQ(Order().id, kOrderId);
        _client->SetProject(Project("other"));
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Canceled);
    }

    TEST_F(ArtGenGpuClientTest, AnOrdersFileThatDoesNotParseIsKeptAsBad) {
        const Path file = User() / kArtGenGpuOrdersFile;
        ASSERT_TRUE(CreateDirectories(User().View()).has_value());
        ASSERT_TRUE(WritePrivateFile(file.View(), "{\"projects\": [").has_value());
        Start();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::None);
        EXPECT_FALSE(_client->GetStoreNotice().empty());
        EXPECT_EQ(TextOf(Path(Format("{}.bad", file.View()))), "{\"projects\": [");

        Submit();
        EXPECT_TRUE(IsPrivateFile(file.View()));
        Start();
        EXPECT_EQ(Order().phase, ArtGenGpuPhase::Sending);
    }

}  // namespace BECore::Tests
