#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Common/ControlTestSupport.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Inbox/ArtInbox.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <gtest/gtest.h>

// An orders file that cannot be read now is not one with no orders: nothing is ordered over it and nothing is taken for nobody's
namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://build.example.org";
        constexpr StringView kStatusReady = R"({"machine": {"state": "online"}, "presets": ["sprite"]})";
        constexpr StringView kOrderId = "o1";
        constexpr StringView kBrokenOrders = "{\"projects\": [";

        String OrderAnswer(StringView state) {
            return Format(R"({{"id": "o1", "state": "{}"}})", state);
        }

        class ArtGenGpuUnreadTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeDirectory(User());
                MakeDirectory(Project());
                Start();
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            Path Project(const char* name = "project") const {
                return Path(_folder.PathOf(name));
            }

            Path Orders() const {
                return User() / kArtGenGpuOrdersFile;
            }

            static ArtGenGpuLogin Login() {
                ArtGenGpuLogin login;
                login.url = String(kUrl);
                login.token = TodoSecret(String(kArtGenGpuTestToken));
                return login;
            }

            static void Script(FakeArtGenGpuServer& server) {
                server.Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, String(kStatusReady));
                server.Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
                server.Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("queued"));
                server.Answer(ArtGenGpuMethod::Post, ArtGenGpuCancelPath(kOrderId), 200, "{}");
            }

            /// A new run of the editor over the same folders
            void Start() {
                _client.reset();
                auto server = MakeUnique<FakeArtGenGpuServer>();
                _server = server.get();
                Script(*_server);
                _client = MakeUnique<ArtGenGpuClient>(std::move(server), User());
                _client->SetLogin(Login());
                _client->SetProject(Project());
            }

            std::expected<void, String> Submit() {
                return _client->Submit({"game", "sprite", 2, "artgen-order: 1\n{}\n", {}});
            }

            /// Frames at one moment @p wait later, until everything that is due has been asked and answered
            void Pump(seconds wait = seconds(0)) {
                constexpr int kFrames = 12;
                _now += wait;
                for (int frame = 0; frame < kFrames; ++frame) {
                    _client->Tick(_now);
                }
            }

            /// Past the wait between two tries of the file, and past the one between two looks at an order
            void PumpNextTry() {
                Pump(seconds(60));
            }

            size_t Posts() const {
                size_t count = 0;
                for (const FakeArtGenGpuServer::Seen& seen : _server->GetSeen()) {
                    count += seen.method == ArtGenGpuMethod::Post && StringView(seen.path) == kArtGenGpuOrdersPath ? 1u : 0u;
                }
                return count;
            }

            TestTempFolder _folder{"artgen_gpu_unread"};
            FakeArtGenGpuServer* _server = nullptr;
            UniquePtr<ArtGenGpuClient> _client;
            ArtGenGpuClock::time_point _now = ArtGenGpuClock::time_point(std::chrono::hours(1));
        };

    }  // namespace

    TEST_F(ArtGenGpuUnreadTest, AFileHeldAtTheProjectRefusesAnOrderAndTheKeptOneShowsOnceItReads) {
        ASSERT_TRUE(Submit().has_value());
        Pump();
        ASSERT_EQ(_client->GetOrder().phase, ArtGenGpuPhase::Queued);
        const String kept = ReadFile(Orders());
        LockedFile lock(Orders());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        Start();
        const auto refused = Submit();
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(StringView(refused.error()).find(kArtGenGpuOrdersFile), StringView::npos) << refused.error().c_str();
        EXPECT_FALSE(_client->GetStoreNotice().empty());
        Pump();
        PumpNextTry();
        EXPECT_EQ(Posts(), 0u);
        EXPECT_FALSE(_client->TakeRestored());
        EXPECT_TRUE(_client->GetNextRequestTime().has_value());

        lock.Unlock();
        EXPECT_EQ(ReadFile(Orders()), kept);
        PumpNextTry();
        EXPECT_TRUE(_client->TakeRestored());
        EXPECT_EQ(_client->GetOrder().phase, ArtGenGpuPhase::Queued);
        EXPECT_EQ(_client->GetOrder().id, kOrderId);
        EXPECT_TRUE(_client->GetStoreNotice().empty());
        EXPECT_FALSE(Submit().has_value());
        PumpNextTry();
        EXPECT_EQ(Posts(), 0u);
    }

    TEST_F(ArtGenGpuUnreadTest, AnOrderThatCannotBeKeptIsRefusedAndNeverLeaves) {
        ASSERT_TRUE(Submit().has_value());
        _client->Cancel();
        const String kept = ReadFile(Orders());
        LockedFile lock(Orders());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        EXPECT_FALSE(Submit().has_value());
        Pump();
        PumpNextTry();
        EXPECT_EQ(Posts(), 0u);
        EXPECT_EQ(_client->GetOrder().phase, ArtGenGpuPhase::Canceled);

        lock.Unlock();
        EXPECT_EQ(ReadFile(Orders()), kept);
    }

    TEST_F(ArtGenGpuUnreadTest, AnOrderWaitsUntilTheFileSaysItMayHaveLeft) {
        ASSERT_TRUE(Submit().has_value());
        LockedFile lock(Orders());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        Pump();
        PumpNextTry();
        EXPECT_EQ(Posts(), 0u);
        EXPECT_FALSE(_client->GetStoreNotice().empty());

        lock.Unlock();
        PumpNextTry();
        PumpNextTry();
        EXPECT_EQ(Posts(), 1u);
        EXPECT_EQ(_client->GetOrder().id, kOrderId);
        EXPECT_TRUE(_client->GetStoreNotice().empty());
    }

    TEST_F(ArtGenGpuUnreadTest, WhatChangedWhileTheFileWasHeldReachesItAlsoAfterASwitchOfTheProject) {
        ASSERT_TRUE(Submit().has_value());
        Pump();
        ASSERT_EQ(_client->GetOrder().phase, ArtGenGpuPhase::Queued);
        LockedFile lock(Orders());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("failed"));
        PumpNextTry();
        ASSERT_EQ(_client->GetOrder().phase, ArtGenGpuPhase::Failed);
        EXPECT_FALSE(_client->GetStoreNotice().empty());

        _client->SetProject(Project("other"));
        lock.Unlock();
        PumpNextTry();
        PumpNextTry();

        Start();
        EXPECT_EQ(_client->GetOrder().phase, ArtGenGpuPhase::Failed);
        EXPECT_EQ(_client->GetOrder().id, kOrderId);
    }

    TEST_F(ArtGenGpuUnreadTest, ABrokenFileNeverReplacesAnOlderCopy) {
        const Path older = Path(Format("{}.bad", Orders().View()));
        const Path next = Path(Format("{}.bad.2", Orders().View()));
        WriteFile(older, "older");
        // As the editor writes it: the file put aside is renamed, so it keeps these rights
        ASSERT_TRUE(WritePrivateFile(Orders().View(), kBrokenOrders).has_value());

        Start();

        EXPECT_EQ(ReadFile(older), "older");
        EXPECT_EQ(ReadFile(next), kBrokenOrders);
        EXPECT_TRUE(IsPrivateFile(next.View()));
        EXPECT_FALSE(_client->GetStoreNotice().empty());
        EXPECT_TRUE(Submit().has_value());
    }

    TEST_F(ArtGenGpuUnreadTest, ARowThatCannotBeReadIsCopiedOnceAndOverNothing) {
        const Path older = Path(Format("{}.bad", Orders().View()));
        const String root = String(Project().View());
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Key("projects");
        writer.BeginArray();
        writer.BeginObject();
        writer.Key("open");
        writer.Raw(R"({"key": ""})");
        writer.Member("root", StringView(root));
        writer.EndObject();
        writer.EndArray();
        writer.EndObject();
        ASSERT_TRUE(WritePrivateFile(Orders().View(), text).has_value());
        WriteFile(older, "older");

        Start();
        Start();

        EXPECT_EQ(ReadFile(older), "older");
        EXPECT_EQ(ReadFile(Path(Format("{}.bad.2", Orders().View()))), text);
        EXPECT_FALSE(PathExists(Path(Format("{}.bad.3", Orders().View()))));
    }

    TEST_F(ArtGenGpuUnreadTest, TheInboxTakesNothingWhileTheOrdersFileIsHeld) {
        ASSERT_TRUE(Submit().has_value());
        Pump();
        ASSERT_EQ(_client->GetOrder().id, kOrderId);
        ASSERT_TRUE(WriteArtGenGpuLogin(User(), Login()).has_value());
        ArtInbox inbox;
        inbox.SetRoot(Project().View());
        auto transport = MakeUnique<FakeArtGenGpuServer>();
        FakeArtGenGpuServer& server = *transport;
        server.Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200,
                      R"({"orders": [{"id": "o1", "key": "a", "app": "project", "state": "done"}, {"id": "o2", "key": "b", "app": "project", "state": "done"}]})");
        ArtInboxServer reader(inbox, std::move(transport), User());
        const auto pump = [&](seconds wait) {
            _now += wait;
            for (int frame = 0; frame < 12; ++frame) {
                reader.Tick(_now, kUrl, 1);
            }
        };
        const auto asked = [&server](StringView path) {
            return std::count_if(server.GetSeen().begin(), server.GetSeen().end(), [path](const FakeArtGenGpuServer::Seen& seen) { return StringView(seen.path) == path; });
        };
        LockedFile lock(Orders());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        pump(seconds(0));
        EXPECT_EQ(asked(ArtGenGpuOrderPath("o1")), 0);
        EXPECT_EQ(asked(ArtGenGpuOrderPath("o2")), 0);
        EXPECT_FALSE(reader.GetNotice().empty());

        lock.Unlock();
        pump(seconds(120));
        EXPECT_EQ(asked(ArtGenGpuOrderPath("o1")), 0);
        EXPECT_EQ(asked(ArtGenGpuOrderPath("o2")), 1);
    }

    /// The order read late becomes the run again, as at a restart
    class ArtGenGpuUnreadSessionTest : public ::testing::Test {
    protected:
        void SetUp() override {
            MakeDirectory(App());
            Start();
            ASSERT_TRUE(_session->SignInGpu(kUrl, TodoSecret(String(kArtGenGpuTestToken))).has_value());
        }

        Path App() const {
            return Path(_folder.PathOf("game"));
        }

        Path User() const {
            return Path(_folder.PathOf("user"));
        }

        void Start() {
            _session.reset();
            _service = MakeUnique<ControlService>();
            _session = MakeUnique<ArtGenSession>([] { return 100.0; });
            auto server = MakeUnique<FakeArtGenGpuServer>();
            _server = server.get();
            _server->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, String(kStatusReady));
            _server->Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");
            _server->Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath(kOrderId), 200, OrderAnswer("queued"));
            _session->SetAppRoot(App().View());
            _session->RegisterControl(*_service);
            _session->SetLocalServiceAvailable(false);
            _session->EnableGpu(std::move(server), User(), Path(__FILE__).Parent().Parent().Parent() / "tools" / "artgen");
        }

        void Pump() {
            _now += seconds(60);
            for (int frame = 0; frame < 16; ++frame) {
                _session->TickGpu(_now);
            }
        }

        ControlReply Generate(StringView subject) {
            ControlReply response;
            _service->Post(MakeRequestText(++_nextId, "artgen_generate", Format(R"({{"preset":"sprite","subject":"{}","provider":"gpu"}})", subject)),
                           [&](const String& reply) { response = ControlReply(StringView(reply.c_str(), reply.size())); });
            _service->Drain();
            _service->EndFrame();
            return response;
        }

        TestTempFolder _folder{"artgen_gpu_unread_session"};
        std::chrono::steady_clock::time_point _now{std::chrono::hours(1)};
        UniquePtr<ControlService> _service;
        UniquePtr<ArtGenSession> _session;
        FakeArtGenGpuServer* _server = nullptr;
        int64_t _nextId = 0;
    };

    TEST_F(ArtGenGpuUnreadSessionTest, AnOrderReadLateIsTheRunAgain) {
        ASSERT_TRUE(Generate("a gem").IsOk());
        Pump();
        ASSERT_EQ(_session->GetRun().state, ArtGenRunState::Queued);
        LockedFile lock(User() / kArtGenGpuOrdersFile);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        Start();
        Pump();
        EXPECT_EQ(_session->GetRun().state, ArtGenRunState::Idle);
        EXPECT_FALSE(Generate("a coin").IsOk());

        lock.Unlock();
        Pump();

        EXPECT_EQ(_session->GetRun().state, ArtGenRunState::Queued);
        EXPECT_EQ(_session->GetRun().subject, "a gem");
        const auto posted = std::count_if(_server->GetSeen().begin(), _server->GetSeen().end(),
                                          [](const FakeArtGenGpuServer::Seen& seen) { return seen.method == ArtGenGpuMethod::Post && StringView(seen.path) == kArtGenGpuOrdersPath; });
        EXPECT_EQ(posted, 0);
    }

}  // namespace BECore::Tests
