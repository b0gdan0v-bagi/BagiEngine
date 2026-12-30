#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Common/ArtGenGpuAnswers.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/JsonDoc.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Inbox/ArtInboxControl.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://build.example.org";

        struct Row {
            String id;
            String app = "project";
            String state = "done";
            String key = "another-editor";
        };

        /// The answer of `GET /orders`
        String ListAnswer(const Vector<Row>& rows) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Key("orders");
            writer.BeginArray();
            for (const Row& row : rows) {
                writer.BeginObject();
                writer.Member("id", StringView(row.id));
                writer.Member("key", StringView(row.key));
                writer.Member("app", StringView(row.app));
                writer.Member("state", StringView(row.state));
                writer.EndObject();
            }
            writer.EndArray();
            writer.EndObject();
            return text;
        }

        class ArtInboxServerTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ASSERT_TRUE(CreateDirectories(Project().View()).has_value());
                Start();
                SignIn(kArtGenGpuTestToken);
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            Path Project(const char* name = "project") const {
                return Path(_folder.PathOf(name));
            }

            Path Output(StringView id, StringView name) const {
                return ArtGenGpuOutputFolder(Project(), id) / name;
            }

            bool Exists(StringView id, StringView name) const {
                return GetFileInfo(Output(id, name).View()).has_value();
            }

            /// A new run of the editor over the same folders
            void Start() {
                _session.reset();
                _session = MakeUnique<ArtGenSession>();
                _session->EnableGpu(MakeUnique<FakeArtGenGpuServer>(), User(), Path(_folder.PathOf("engine")));
                _session->SetAppRoot(Project().View());
                auto server = MakeUnique<FakeArtGenGpuServer>();
                _server = server.get();
                _session->EnableArtInboxServer(std::move(server), User());
            }

            void SignIn(StringView token) {
                ASSERT_TRUE(_session->SignInGpu(kUrl, TodoSecret(String(token))).has_value());
            }

            void List(const Vector<Row>& rows) {
                _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, ListAnswer(rows));
            }

            /// A done order of the pictures @p names, whose bytes are their names and whose seeds count from 1; @p choices are the server's
            /// words of the first ones
            void Order(StringView id, const Vector<String>& names, const Vector<String>& choices = {}) {
                Vector<ArtGenGpuMadeFile> files;
                for (const String& name : names) {
                    const String choice = files.size() < choices.size() ? choices[files.size()] : String();
                    files.push_back({name, name, static_cast<int64_t>(files.size()) + 1, choice});
                }
                _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(id), 200, ArtGenGpuOrderAnswer(id, "done", files));
                for (size_t n = 0; n < names.size(); ++n) {
                    _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath(id, static_cast<uint32_t>(n)), 200, names[n]);
                }
            }

            /// Frames at one moment, until everything that is due has been asked and answered
            void Pump() {
                constexpr int kFrames = 16;
                for (int frame = 0; frame < kFrames; ++frame) {
                    _session->TickArtInbox(_now);
                }
            }

            void PumpAfter(seconds wait) {
                _now += wait;
                Pump();
            }

            size_t Asked(StringView path) const {
                return static_cast<size_t>(std::count_if(_server->GetSeen().begin(), _server->GetSeen().end(), [path](const auto& seen) { return StringView(seen.path) == path; }));
            }

            ArtInboxAnswer Inbox(StringView params = "{}") {
                auto answer = _session->HandleInbox(JsonDoc(params));
                EXPECT_TRUE(answer.has_value()) << (answer ? "" : answer.error().message.c_str());
                return answer ? std::move(*answer) : ArtInboxAnswer{};
            }

            /// The one inbox order
            ArtInboxRowAnswer Row() {
                const ArtInboxAnswer answer = Inbox();
                EXPECT_EQ(Require(answer.orders).size(), 1u);
                return Require(answer.orders).empty() ? ArtInboxRowAnswer{} : Require(answer.orders)[0];
            }

            void Choose(int64_t seed) {
                Inbox(StringView(Format(R"({{"order":"{}","seed":{},"choice":"chosen"}})", Row().id, seed)));
            }

            /// The bodies of the choices sent for the order @p id
            Vector<String> Posted(StringView id) const {
                const String path = ArtGenGpuChoicePath(id);
                Vector<String> bodies;
                for (const auto& seen : _server->GetSeen()) {
                    if (seen.path == path) {
                        bodies.push_back(seen.body);
                    }
                }
                return bodies;
            }

            void TakeChoices(StringView id, int status = 200) {
                _server->Answer(ArtGenGpuMethod::Post, ArtGenGpuChoicePath(id), status, "{}");
            }

            ArtInboxServer& Reader() {
                return *_session->GetArtInboxServer();
            }

            TestTempFolder _folder{"art_inbox_server"};
            UniquePtr<ArtGenSession> _session;
            FakeArtGenGpuServer* _server = nullptr;
            ArtGenGpuClock::time_point _now = ArtGenGpuClock::time_point(seconds(1000));
        };

    }  // namespace

    TEST_F(ArtInboxServerTest, AnOrderAnotherEditorMadeIsTakenAndListed) {
        List({{"o1"}, {"o2", "project", "running"}});
        Order("o1", {"a.png", "b.png"});

        Pump();

        EXPECT_TRUE(Exists("o1", "a.png"));
        EXPECT_TRUE(Exists("o1", "b.artgen.json"));
        EXPECT_EQ(Asked(ArtGenGpuOrderPath("o2")), 0u);
        const ArtInboxAnswer answer = Inbox();
        ASSERT_EQ(Require(answer.orders).size(), 1u);
        EXPECT_EQ(Require(answer.orders)[0].count, 2u);
        EXPECT_FALSE(answer.remote.has_value());
        EXPECT_FALSE(answer.notice.has_value());
    }

    TEST_F(ArtInboxServerTest, ARestartDownloadsNothingAgain) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        Pump();
        // What the person threw away stays away
        ASSERT_TRUE(RemoveTree(ArtGenGpuOutputFolder(Project(), "o1").View()).has_value());

        Start();
        List({{"o1"}});
        Order("o1", {"a.png"});
        Pump();

        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), 1u);
        EXPECT_EQ(_server->GetSeen().size(), 1u);
    }

    TEST_F(ArtInboxServerTest, TheOpenOrderOfTheClientIsLeftToIt) {
        ArtGenGpuProjectOrders orders;
        orders.open.emplace();
        orders.open->key = "my-key";
        orders.open->url = String(kUrl);
        orders.open->id = "mine";
        orders.open->app = "project";
        orders.open->preset = "sprite";
        ASSERT_TRUE(SaveArtGenGpuOrders(User(), Project().View(), orders).has_value());
        // The second row is the order whose `POST` is not answered yet: only its key tells
        List({{"mine"}, {"unnamed", "project", "done", "my-key"}, {"o1"}});
        Order("o1", {"a.png"});

        Pump();

        EXPECT_EQ(Asked(ArtGenGpuOrderPath("mine")), 0u);
        EXPECT_EQ(Asked(ArtGenGpuOrderPath("unnamed")), 0u);
        EXPECT_TRUE(Exists("o1", "a.png"));
    }

    TEST_F(ArtInboxServerTest, AnOrderOfAnotherAppIsTakenOnlyWhenAskedFor) {
        List({{"o1", "korovani"}});
        Order("o1", {"a.png"});
        Pump();

        const ArtInboxAnswer listed = Inbox();
        ASSERT_EQ(Require(listed.remote).size(), 1u);
        EXPECT_EQ(Require(listed.remote)[0].madeFor, Optional<String>(String("korovani")));
        EXPECT_FALSE(Require(listed.remote)[0].fetching);
        EXPECT_EQ(Asked(ArtGenGpuOrderPath("o1")), 0u);
        const auto unknown = _session->HandleInbox(JsonDoc(R"({"get":"o7"})"));
        ASSERT_FALSE(unknown.has_value());
        EXPECT_EQ(unknown.error().code, kArtInboxNoOrderCode);

        EXPECT_TRUE(Require(Inbox(R"({"get":"o1"})").remote)[0].fetching);
        Pump();

        EXPECT_TRUE(Exists("o1", "a.png"));
        EXPECT_FALSE(Inbox().remote.has_value());
    }

    TEST_F(ArtInboxServerTest, AFileThatIsNotTheOnePromisedIsAskedAgainAndThenLeftOut) {
        List({{"o1"}});
        Order("o1", {"a.png", "b.png"});
        _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath("o1", 0), 200, "a.pnh");

        Pump();
        EXPECT_TRUE(Inbox().notice.has_value());
        EXPECT_FALSE(Exists("o1", "a.png"));
        PumpAfter(kArtGenGpuFirstRetry);
        PumpAfter(kArtGenGpuFirstRetry * 2);

        EXPECT_EQ(Asked(ArtGenGpuFilePath("o1", 0)), size_t{kArtGenGpuFileAttempts});
        EXPECT_FALSE(Exists("o1", "a.png"));
        EXPECT_FALSE(Exists("o1", "a.artgen.json"));
        EXPECT_TRUE(Exists("o1", "b.png"));
        EXPECT_TRUE(Inbox().notice.has_value());
        const size_t asked = _server->GetSeen().size();
        Inbox(R"({"refresh":true})");
        Pump();
        EXPECT_EQ(_server->GetSeen().size(), asked + 2);  // the list and the choices of the order
        EXPECT_EQ(Asked(ArtGenGpuFilePath("o1", 0)), size_t{kArtGenGpuFileAttempts});
    }

    TEST_F(ArtInboxServerTest, ARefusedRowIsWarnedOfWhenTheFilesAreTakenAndNotAtALaterLook) {
        List({{"o1"}});
        Order("o1", {"a.png", "no/name.png"});
        const LogRecorder log;

        Pump();
        const size_t looks = Asked(ArtGenGpuOrderPath("o1"));
        Reader().SetPanelOpen(true);
        Pump();
        LogEvent::Flush();

        ASSERT_GT(Asked(ArtGenGpuOrderPath("o1")), looks);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"files of an order are not taken"}), 1u);
    }

    TEST_F(ArtInboxServerTest, AFileTheServerDroppedLeavesASentenceAndNoFile) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuFilePath("o1", 0), 410, {});

        Pump();

        EXPECT_FALSE(Exists("o1", "a.png"));
        EXPECT_TRUE(Inbox().notice.has_value());
        EXPECT_FALSE(Inbox().remote.has_value());
        PumpAfter(kArtGenGpuMaxRetry);
        EXPECT_EQ(Asked(ArtGenGpuFilePath("o1", 0)), 1u);
    }

    TEST_F(ArtInboxServerTest, ARefusedTokenStopsEveryRequestUntilTheNextSignIn) {
        SignIn("not-the-token");
        List({{"o1"}});
        Order("o1", {"a.png"});

        Pump();
        EXPECT_TRUE(Inbox(R"({"refresh":true})").notice.has_value());
        PumpAfter(kArtGenGpuMaxRetry);
        EXPECT_EQ(_server->GetSeen().size(), 1u);
        EXPECT_FALSE(Reader().GetNextRequestTime().has_value());

        SignIn(kArtGenGpuTestToken);
        Pump();
        EXPECT_TRUE(Exists("o1", "a.png"));
        EXPECT_FALSE(Inbox().notice.has_value());
    }

    TEST_F(ArtInboxServerTest, WithNoConnectionItWaitsAndTriesAgain) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        _server->SetOffline(true);

        Pump();
        EXPECT_TRUE(Inbox().notice.has_value());
        _server->SetOffline(false);
        Pump();
        EXPECT_EQ(_server->GetSeen().size(), 1u);
        PumpAfter(kArtGenGpuFirstRetry);

        EXPECT_TRUE(Exists("o1", "a.png"));
        EXPECT_FALSE(Inbox().notice.has_value());
    }

    TEST_F(ArtInboxServerTest, ASwitchOfTheProjectDropsTheRequestInFlightAndSigningOutSendsNothing) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        _server->Hold(true);
        Pump();
        ASSERT_TRUE(CreateDirectories(Project("second").View()).has_value());

        _session->SetAppRoot(Project("second").View());
        Pump();

        EXPECT_EQ(_server->GetCancels(), 1);
        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), 2u);
        ASSERT_TRUE(_session->SignOutGpu().has_value());
        Pump();
        EXPECT_EQ(_server->GetCancels(), 2);
        EXPECT_EQ(_server->GetSeen().size(), 2u);
        EXPECT_FALSE(Exists("o1", "a.png"));
    }

    TEST_F(ArtInboxServerTest, TheListIsAskedAgainOnlyWhileThePanelIsOpen) {
        List({});
        Pump();
        PumpAfter(kArtInboxListInterval);
        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), 1u);
        EXPECT_FALSE(Reader().GetNextRequestTime().has_value());

        Reader().SetPanelOpen(true);
        Pump();
        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), 2u);
        EXPECT_EQ(Reader().GetNextRequestTime(), Optional<ArtGenGpuClock::time_point>(_now + kArtInboxListInterval));
        PumpAfter(kArtInboxListInterval);
        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), 3u);
    }

    TEST_F(ArtInboxServerTest, TheChoicesOfAFreshlyTakenOrderAreInTheInbox) {
        List({{"o1"}});
        Order("o1", {"a.png", "b.png"}, {"", "chosen"});

        Pump();

        EXPECT_EQ(Row().chosen, Optional<int64_t>(2));
        EXPECT_TRUE(Posted("o1").empty());
    }

    TEST_F(ArtInboxServerTest, AChoiceMadeHereIsPostedOnceForItsFile) {
        List({{"o1"}});
        Order("o1", {"a.png", "b.png"});
        TakeChoices("o1");
        Pump();

        Choose(2);
        Pump();
        Order("o1", {"a.png", "b.png"}, {"", "chosen"});
        Reader().SetPanelOpen(true);
        Pump();

        ASSERT_EQ(Posted("o1").size(), 1u);
        EXPECT_EQ(Posted("o1")[0], R"({"files":{"1":"chosen"}})");
        EXPECT_EQ(Row().chosen, Optional<int64_t>(2));
    }

    TEST_F(ArtInboxServerTest, AChoiceMadeOfflineIsSentOnceAfterARestart) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        Pump();
        _server->SetOffline(true);
        Choose(1);
        Pump();

        Start();
        List({{"o1"}});
        Order("o1", {"a.png"});
        TakeChoices("o1", 500);
        Pump();
        TakeChoices("o1");
        PumpAfter(kArtGenGpuFirstRetry);
        ASSERT_EQ(Posted("o1").size(), 2u);  // the one the server could not serve, and the one it took

        Start();
        List({{"o1"}});
        Order("o1", {"a.png"}, {"chosen"});
        Pump();

        EXPECT_TRUE(Posted("o1").empty());
        EXPECT_EQ(Row().chosen, Optional<int64_t>(1));
    }

    TEST_F(ArtInboxServerTest, ARefusedChoiceIsNotSentAgainBeforeARefresh) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        TakeChoices("o1", 409);
        Pump();
        Reader().SetPanelOpen(true);

        Choose(1);
        Pump();
        EXPECT_TRUE(Inbox().notice.has_value());
        PumpAfter(kArtInboxListInterval);
        EXPECT_EQ(Posted("o1").size(), 1u);
        EXPECT_EQ(Row().chosen, Optional<int64_t>(1));

        Inbox(R"({"refresh":true})");
        Pump();
        EXPECT_EQ(Posted("o1").size(), 2u);
    }

    TEST_F(ArtInboxServerTest, APickedOrderTheListDidNotNameDoneAsksForTheListOnce) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        Pump();
        const String id = Row().id;
        List({});
        Reader().Refresh();
        Pump();
        const size_t lists = Asked(kArtGenGpuOrdersPath);

        Reader().SetPicked(StringView(id));
        Pump();
        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), lists + 1);

        Reader().SetPicked("");
        Reader().SetPicked(StringView(id));
        Pump();
        EXPECT_EQ(Asked(kArtGenGpuOrdersPath), lists + 1);
    }

    TEST_F(ArtInboxServerTest, AMarkOfTheWebPageIsSeenAfterARefresh) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        Pump();

        Order("o1", {"a.png"}, {"rejected"});
        Inbox(R"({"refresh":true})");
        Pump();

        const ArtInboxAnswer answer = Inbox(StringView(Format(R"({{"order":"{}"}})", Row().id)));
        EXPECT_TRUE(Require(answer.variants)[0].rejected);
        EXPECT_TRUE(Posted("o1").empty());
    }

    TEST_F(ArtInboxServerTest, AskingAgainAndAgainStillTakesTheNextOrder) {
        List({{"o1"}});
        Order("o1", {"a.png"});
        Pump();
        List({{"o1"}, {"o2"}});
        Order("o2", {"b.png"});

        // An agent that polls with `refresh`, faster than the server answers
        constexpr int kFrames = 16;
        for (int frame = 0; frame < kFrames; ++frame) {
            Reader().Refresh();
            _session->TickArtInbox(_now);
        }

        EXPECT_TRUE(Exists("o2", "b.png"));
    }

    TEST_F(ArtInboxServerTest, TheOpenOrdersAreThoseTheLastListNamedQueuedOrRunning) {
        EXPECT_FALSE(Reader().GetOpenOrders().has_value());
        List({{"a", "project", "queued"}, {"b", "project", "running"}, {"c", "project", "failed"}});
        Reader().AskList();
        PumpAfter(seconds(60));
        EXPECT_EQ(Reader().GetOpenOrders(), Optional<int32_t>(2));

        List({});
        Reader().AskList();
        Pump();
        EXPECT_EQ(Reader().GetOpenOrders(), Optional<int32_t>(0));

        ASSERT_TRUE(_session->SignOutGpu().has_value());
        Pump();
        EXPECT_FALSE(Reader().GetOpenOrders().has_value());
    }

    TEST_F(ArtInboxServerTest, ARunThatMadeModelsGivesOnlyThem) {
        List({{"o1"}});
        Order("o1", {"chair.png", "chair.glb", "chair.raw.glb"});

        Pump();

        EXPECT_TRUE(Exists("o1", "chair.glb"));
        EXPECT_EQ(Asked(ArtGenGpuFilePath("o1", 0)), 0u);
        EXPECT_EQ(Asked(ArtGenGpuFilePath("o1", 2)), 0u);
        EXPECT_FALSE(Inbox().notice.has_value());
    }

}  // namespace BECore::Tests
