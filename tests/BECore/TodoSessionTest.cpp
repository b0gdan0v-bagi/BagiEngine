#include <BECore/File/File.h>
#include <BECore/TodoFakeTransport.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/Todo/NullTodoTransport.h>
#include <Widgets/Todo/TodoSession.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/Socket.h>
#include <Widgets/Todo/HttpTodoTransport.h>
#include <atomic>
#include <thread>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kEntries = R"([{"id": "a-one", "title": "First", "area": "engine", "status": "open"}, {"id": "b-two", "title": "Second", "area": "engine", "status": "review"}])";
        constexpr StringView kOneEntry = R"([{"id": "a-one", "title": "First", "area": "engine", "status": "open"}])";
        constexpr StringView kAreas = R"([{"id": "engine", "title": "Engine"}, {"id": "owner", "title": "Owner", "stopped": true}])";
        constexpr StringView kTags = R"([{"name": "ui", "entries": 3, "live": 2}, {"name": "web", "entries": 1, "live": 1}])";
        constexpr StringView kStoredEntry = R"({"id": "stored-id", "title": "T", "area": "engine", "status": "open"})";
        constexpr StringView kAddress = "https://todo.example.org";
        constexpr double kSignInInterval = 5.0;

        double g_now = 0;

        double FakeNow() {
            return g_now;
        }

        TodoNewEntry MakeNewEntry() {
            TodoNewEntry entry;
            entry.id = "new-one";
            entry.area = "engine";
            entry.title = "T";
            entry.inbox = true;
            return entry;
        }

        class TodoSessionTest : public ::testing::Test {
        protected:
            void SetUp() override {
                TodoSession::DestroyInstance();
                auto store = MakeUnique<TodoFakeTransport>();
                _store = store.get();
                _store->SetEntries(String(kEntries));
                _store->SetAreas(String(kAreas));
                _store->SetTags(String(kTags));
                Session().SetTransport(std::move(store));
                Session().SetUserDirectory(User());
                g_now = 1000;
                Session().SetClock(&FakeNow);
            }

            void TearDown() override {
                TodoSession::DestroyInstance();
            }

            static TodoSession& Session() {
                return TodoSession::GetInstance();
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            void SignIn() {
                TodoLogin login;
                login.url = String(kAddress);
                login.token = TodoSecret(String(kTodoTestToken));
                login.name = "Person";
                ASSERT_TRUE(WriteTodoLogin(User(), login).has_value());
                Session().ReloadSignIn();
                ASSERT_EQ(Session().GetState(), TodoState::Idle);
            }

            /// Refreshes and plays the frames until the store has answered
            void RefreshAndSettle() {
                Session().Refresh();
                Session().Update();
                ASSERT_FALSE(Session().IsBusy());
            }

            /// Starts the sign-in and plays the frame that takes the start answer: the code is shown and the first poll is due after the interval
            void StartFlow() {
                ASSERT_TRUE(Session().StartSignIn(kAddress).has_value());
                ASSERT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Starting);
                Session().Update();
                ASSERT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Waiting);
            }

            /// Lets @p seconds pass and plays one frame
            void Tick(double seconds) {
                g_now += seconds;
                Session().Update();
            }

            /// The poll that is due goes out in one frame and its answer is taken in the next
            void PollWith(double interval) {
                Tick(interval);
                Session().Update();
            }

            void PollOnce() {
                PollWith(kSignInInterval);
            }

            /// No text the person can see holds the secret or the token
            void ExpectNothingShowsASecret() {
                for (const String& text : {Session().GetStatusText(), Session().GetSignIn().GetText(), Session().GetSignIn().GetCode(), Session().GetSignIn().GetPage()}) {
                    EXPECT_EQ(StringView(text).find(kTodoTestSecret), StringView::npos) << text;
                    EXPECT_EQ(StringView(text).find(kTodoTestToken), StringView::npos) << text;
                }
                const String printed = Format("{} {}", Session().GetSignIn(), Session().GetStatusText());
                EXPECT_EQ(StringView(printed).find(kTodoTestSecret), StringView::npos) << printed;
            }

            TestTempFolder _folder{"BagiTodoSessionTest"};
            TodoFakeTransport* _store = nullptr;
        };

    }  // namespace

    TEST_F(TodoSessionTest, NothingIsSentWithoutASignIn) {
        Session().ReloadSignIn();
        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);

        Session().Refresh();
        Session().Update();
        EXPECT_FALSE(Session().SubmitNewEntry(MakeNewEntry()).has_value());

        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
        EXPECT_FALSE(Session().IsBusy());
        EXPECT_TRUE(_store->GetSeen().empty());
    }

    TEST_F(TodoSessionTest, AFileThatCannotBeUsedIsNoSignInWithTheReason) {
        ASSERT_TRUE(WritePrivateFile((User() / kTodoLoginFile).View(), "{\"url\": \"http://todo.example.org\", \"token\": \"x\"}").has_value());

        Session().ReloadSignIn();

        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
        EXPECT_FALSE(Session().GetStatusText().empty());
        EXPECT_TRUE(_store->GetSeen().empty());
    }

    TEST_F(TodoSessionTest, RefreshReadsTheAreasThenTheEntries) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        const uint32_t before = Session().GetVersion();

        Session().Refresh();
        EXPECT_EQ(Session().GetState(), TodoState::Loading);
        EXPECT_TRUE(Session().IsBusy());
        Session().Update();

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        ASSERT_EQ(Session().GetEntries().size(), 2U);
        EXPECT_EQ(Session().GetEntries()[1].id, "b-two");
        ASSERT_EQ(Session().GetAreas().size(), 2U);
        EXPECT_TRUE(Session().GetAreas()[1].stopped);
        EXPECT_NE(Session().GetVersion(), before);
        ASSERT_EQ(_store->GetSeen().size(), 3U);
        EXPECT_EQ(_store->GetSeen()[0].path, "/api/v1/areas");
        EXPECT_EQ(_store->GetSeen()[1].path, "/api/v1/tags");
        EXPECT_TRUE(StringView(_store->GetSeen()[2].path).starts_with("/api/v1/entries?status=open,in%20progress"));
        EXPECT_EQ(_store->GetSeen()[2].address, kAddress);
        ASSERT_EQ(Session().GetTags().size(), 2U);
        EXPECT_EQ(Session().GetTags()[0].name, "ui");
        EXPECT_EQ(Session().GetTags()[1].live, 1);
        _store->ExpectTokenOnlyWhereItBelongs();
    }

    TEST_F(TodoSessionTest, ARefusedTagAnswerFailsTheRefreshBeforeTheEntriesAreAsked) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();
        _store->SetTags(R"({"detail": "no tags for you"})");
        _store->SetTagsStatus(403);
        const size_t asked = _store->CountPath("/api/v1/entries");

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Refused);
        EXPECT_TRUE(Session().GetStatusText().find("no tags for you") != String::npos) << Session().GetStatusText();
        EXPECT_EQ(_store->CountPath("/api/v1/entries"), asked);
        EXPECT_EQ(Session().GetTags().size(), 2U);
        EXPECT_EQ(Session().GetVersion(), version);
    }

    TEST_F(TodoSessionTest, AnUnreadableTagAnswerIsOfflineAndKeepsTheOldTags) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->SetTags("<html>a proxy's page</html>");

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Offline);
        EXPECT_EQ(Session().GetTags().size(), 2U);
    }

    TEST_F(TodoSessionTest, TheVersionMovesForTheTagsOnlyWhenTheyDiffer) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_EQ(Session().GetVersion(), version);

        _store->SetTags(R"([{"name": "ui", "entries": 4, "live": 2}, {"name": "web", "entries": 1, "live": 1}])");
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_NE(Session().GetVersion(), version);
        EXPECT_EQ(Session().GetTags()[0].entries, 4);
    }

    TEST_F(TodoSessionTest, ANotModifiedAnswerChangesNeitherTheRowsNorTheVersion) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetVersion(), version);
        EXPECT_EQ(Session().GetEntries().size(), 2U);
        EXPECT_EQ(_store->GetSeen().back().etag, _store->CurrentEtag());

        _store->SetEntries(String(kOneEntry));
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_NE(Session().GetVersion(), version);
        EXPECT_EQ(Session().GetEntries().size(), 1U);
    }

    TEST_F(TodoSessionTest, ARefusalIsRefusedWithTheStoresWordsAndTheNextRefreshRecovers) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->SetGetStatus(401, R"({"detail": "Not authenticated"})");

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Refused);
        EXPECT_TRUE(Session().GetStatusText().find("Not authenticated") != String::npos) << Session().GetStatusText();

        _store->SetGetStatus(0);
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_TRUE(Session().GetStatusText().empty());
    }

    TEST_F(TodoSessionTest, OfflineKeepsTheRowsAndTheNextRefreshRecovers) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();
        _store->SetOffline(true);

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Offline);
        EXPECT_FALSE(Session().GetStatusText().empty());
        EXPECT_EQ(Session().GetEntries().size(), 2U);
        EXPECT_EQ(Session().GetVersion(), version);

        _store->SetOffline(false);
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
    }

    TEST_F(TodoSessionTest, AnswerThatIsNotUnderstoodKeepsTheOldRows) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();
        _store->SetEntries("<html>a proxy's page</html>");

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Offline);
        EXPECT_EQ(Session().GetEntries().size(), 2U);
        EXPECT_EQ(Session().GetVersion(), version);
        EXPECT_EQ(Session().GetStatusText().find("proxy"), String::npos) << "a text of the store is not shown";
    }

    TEST_F(TodoSessionTest, OneRequestIsInFlightAtATime) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->Hold(true);

        Session().Refresh();
        Session().Refresh();
        const auto refused = Session().SubmitNewEntry(MakeNewEntry());

        EXPECT_FALSE(refused.has_value());
        EXPECT_EQ(_store->GetSeen().size(), 1U);
        Session().Update();
        EXPECT_EQ(Session().GetState(), TodoState::Loading);

        _store->Hold(false);
        _store->Deliver();
        Session().Update();
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(_store->GetSeen().size(), 3U);
    }

    TEST_F(TodoSessionTest, ASubmittedEntryIsPostedAndDone) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->SetPostAnswer(201, String(kStoredEntry));

        ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
        EXPECT_TRUE(Session().IsBusy());
        EXPECT_FALSE(Session().TakeSubmitResult().has_value());
        Session().Update();

        const auto result = Session().TakeSubmitResult();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->kind, TodoSubmitKind::Done);
        EXPECT_EQ(result->id, "stored-id");
        EXPECT_FALSE(Session().TakeSubmitResult().has_value());
        ASSERT_EQ(_store->GetSeen().size(), 1U);
        const TodoFakeTransport::Seen& seen = _store->GetSeen()[0];
        EXPECT_EQ(seen.method, TodoMethod::Post);
        EXPECT_EQ(seen.path, "/api/v1/entries");
        EXPECT_TRUE(seen.body.find("\"id\":\"new-one\"") != String::npos) << seen.body;
        _store->ExpectTokenOnlyWhereItBelongs();
    }

    TEST_F(TodoSessionTest, ASubmittedEntryTheStoreRefusesIsRefusedWithItsDetail) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        for (const int status : {403, 422}) {
            _store->SetPostAnswer(status, R"({"detail": [{"loc": ["body", "tags"], "msg": "unknown tag"}]})");

            ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
            Session().Update();

            const auto result = Session().TakeSubmitResult();
            ASSERT_TRUE(result.has_value()) << status;
            EXPECT_EQ(result->kind, TodoSubmitKind::Refused) << status;
            EXPECT_TRUE(result->text.find("unknown tag") != String::npos) << result->text;
            EXPECT_EQ(result->id, "new-one");
            EXPECT_FALSE(Session().IsSignInRejected()) << status;
        }
    }

    TEST_F(TodoSessionTest, AnAnswerThatIsNoEntryIsNotDone) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        for (const StringView body : {StringView("<html>maintenance</html>"), StringView("{}"), StringView("")}) {
            _store->SetPostAnswer(200, String(body));

            ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
            Session().Update();

            const auto result = Session().TakeSubmitResult();
            ASSERT_TRUE(result.has_value());
            EXPECT_EQ(result->kind, TodoSubmitKind::Offline) << String(body);
            EXPECT_TRUE(result->text.find("not understood") != String::npos) << result->text;
        }
    }

    TEST_F(TodoSessionTest, TooSlowAndTooManyAreNoRefusal) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        for (const int status : {408, 429}) {
            _store->SetPostAnswer(status, "");
            ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
            Session().Update();
            const auto result = Session().TakeSubmitResult();
            ASSERT_TRUE(result.has_value()) << status;
            EXPECT_EQ(result->kind, TodoSubmitKind::Offline) << status;

            _store->SetGetStatus(status);
            ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
            EXPECT_EQ(Session().GetState(), TodoState::Offline) << status;
            _store->SetGetStatus(0);
        }
    }

    TEST_F(TodoSessionTest, A401OfASubmitOrAHistoryRejectsTheSignInUntilTheStoreAnswersAgain) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->SetPostAnswer(401, R"({"detail": "Not authenticated"})");

        ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
        Session().Update();

        const auto result = Session().TakeSubmitResult();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->kind, TodoSubmitKind::SignInRejected);
        EXPECT_TRUE(Session().IsSignInRejected());
        EXPECT_EQ(Session().GetState(), TodoState::Refused);
        EXPECT_TRUE(Session().GetStatusText().find("Not authenticated") != String::npos) << Session().GetStatusText();

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_FALSE(Session().IsSignInRejected());

        _store->SetEvents("", 401);
        ASSERT_TRUE(Session().RequestEvents("a-one"));
        Session().Update();
        EXPECT_TRUE(Session().IsSignInRejected());
        EXPECT_EQ(Session().GetState(), TodoState::Refused);
    }

    TEST_F(TodoSessionTest, OnlyARejectedSignInIsSignedOverAndOnlyWhileTheFileHoldsIt) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->SetTagsStatus(403);
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_FALSE(Session().IsSignInRejected()) << "a 403 of anything but the areas is a plain refusal";
        EXPECT_FALSE(Session().StartSignIn(kAddress).has_value());

        _store->SetGetStatus(403);
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        ASSERT_TRUE(Session().IsSignInRejected());

        TodoLogin other;
        other.url = String(kAddress);
        other.token = TodoSecret(String("another-editors-token"));
        ASSERT_TRUE(WriteTodoLogin(User(), other).has_value());
        EXPECT_FALSE(Session().StartSignIn(kAddress).has_value()) << "another editor's sign-in is not written over";

        ASSERT_TRUE(RemoveFile((User() / kTodoLoginFile).View()).has_value());
        _store->SetGetStatus(0);
        EXPECT_TRUE(Session().StartSignIn(kAddress).has_value());
    }

    TEST_F(TodoSessionTest, ASubmittedEntryThatDidNotReachTheStoreIsOffline) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->SetOffline(true);

        ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
        Session().Update();

        const auto result = Session().TakeSubmitResult();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->kind, TodoSubmitKind::Offline);
        EXPECT_FALSE(result->text.empty());

        _store->SetOffline(false);
        _store->SetPostAnswer(503, "");
        ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());
        Session().Update();
        const auto unavailable = Session().TakeSubmitResult();
        ASSERT_TRUE(unavailable.has_value());
        EXPECT_EQ(unavailable->kind, TodoSubmitKind::Offline);
    }

    TEST_F(TodoSessionTest, ALateReplyOfADroppedRequestIsIgnoredByItsTag) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->AnswerAfterCancel();
        _store->Hold(true);
        _store->SetPostAnswer(201, String(kStoredEntry));
        ASSERT_TRUE(Session().SubmitNewEntry(MakeNewEntry()).has_value());

        Session().ReloadSignIn();
        Session().Refresh();
        _store->Hold(false);
        _store->Deliver();
        Session().Update();

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        const auto result = Session().TakeSubmitResult();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->kind, TodoSubmitKind::Offline) << "the dropped submit ended when it was dropped, its late answer did not change that";
        EXPECT_GE(_store->GetCancels(), 1);
    }

    TEST_F(TodoSessionTest, ANewTransportTakesOverFromARequestInFlight) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        _store->Hold(true);
        Session().Refresh();
        ASSERT_TRUE(Session().IsBusy());

        auto next = MakeUnique<TodoFakeTransport>();
        TodoFakeTransport* const nextStore = next.get();
        nextStore->SetEntries(String(kOneEntry));
        Session().SetTransport(std::move(next));

        EXPECT_FALSE(Session().IsBusy());
        EXPECT_EQ(Session().GetState(), TodoState::Idle);
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetEntries().size(), 1U);
        EXPECT_EQ(nextStore->GetSeen().size(), 3U);
    }

    TEST_F(TodoSessionTest, TheSameSignInReadAgainKeepsWhatWasReadAndSaidAboutIt) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();
        const size_t entries = Session().GetEntries().size();

        Session().ReloadSignIn();

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetEntries().size(), entries);
        EXPECT_EQ(Session().GetVersion(), version);

        _store->SetGetStatus(401);
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        ASSERT_TRUE(Session().IsSignInRejected());
        Session().ReloadSignIn();
        EXPECT_TRUE(Session().IsSignInRejected());
        EXPECT_EQ(Session().GetState(), TodoState::Refused);
    }

    TEST_F(TodoSessionTest, ASignInThatChangesClearsTheRows) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();

        ASSERT_TRUE(RemoveFile((User() / kTodoLoginFile).View()).has_value());
        Session().ReloadSignIn();

        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
        EXPECT_TRUE(Session().GetEntries().empty());
        EXPECT_NE(Session().GetVersion(), version);
        const size_t asked = _store->GetSeen().size();
        Session().Refresh();
        EXPECT_EQ(_store->GetSeen().size(), asked);
    }

    TEST_F(TodoSessionTest, APollAsksTheEntriesWithTheETagAndNeverShowsLoading) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();
        const size_t asked = _store->GetSeen().size();

        Session().Poll();
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_TRUE(Session().IsBusy());
        Session().Update();

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetVersion(), version);
        ASSERT_EQ(_store->GetSeen().size(), asked + 1);
        EXPECT_TRUE(StringView(_store->GetSeen().back().path).starts_with("/api/v1/entries?status=open,in%20progress"));
        EXPECT_EQ(_store->GetSeen().back().etag, _store->CurrentEtag());
        _store->ExpectTokenOnlyWhereItBelongs();
    }

    TEST_F(TodoSessionTest, APollThatFindsNewRowsReplacesThemAndMovesTheVersion) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();
        _store->SetEntries(String(kOneEntry));

        Session().Poll();
        Session().Update();

        EXPECT_EQ(Session().GetEntries().size(), 1U);
        EXPECT_NE(Session().GetVersion(), version);
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
    }

    TEST_F(TodoSessionTest, APollBeforeTheFirstLoadIsARefresh) {
        ASSERT_NO_FATAL_FAILURE(SignIn());

        Session().Poll();
        EXPECT_EQ(Session().GetState(), TodoState::Loading);
        Session().Update();

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetEntries().size(), 2U);
        EXPECT_EQ(_store->GetSeen().size(), 3U);
    }

    TEST_F(TodoSessionTest, APollThatFailsEndsLikeARefreshAndKeepsTheRows) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->SetOffline(true);

        Session().Poll();
        Session().Update();

        EXPECT_EQ(Session().GetState(), TodoState::Offline);
        EXPECT_EQ(Session().GetEntries().size(), 2U);

        _store->SetOffline(false);
        Session().Poll();
        Session().Update();
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
    }

    TEST_F(TodoSessionTest, ARefreshDuringAPollRunsWhenTheReplyIsTaken) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const size_t asked = _store->GetSeen().size();
        _store->Hold(true);
        Session().Poll();

        Session().Refresh();
        EXPECT_EQ(_store->GetSeen().size(), asked + 1) << "the refresh waits";
        _store->Hold(false);
        _store->Deliver();
        Session().Update();

        EXPECT_EQ(_store->GetSeen().size(), asked + 4) << "the poll, then the areas, the tags and the entries";
        EXPECT_FALSE(Session().IsBusy());
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
    }

    TEST_F(TodoSessionTest, ASignInThatChangesForgetsTheRefreshWaitingForAPoll) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->AnswerAfterCancel();
        _store->Hold(true);
        Session().Poll();
        Session().Refresh();
        const size_t asked = _store->GetSeen().size();

        Session().ReloadSignIn();
        _store->Hold(false);
        _store->Deliver();
        Session().Update();

        EXPECT_EQ(_store->GetSeen().size(), asked);
        EXPECT_EQ(Session().GetState(), TodoState::Idle);
        Session().Poll();
        Session().Update();
        EXPECT_EQ(_store->GetSeen().size(), asked + 3) << "no etag after the reload: the poll is a refresh";
    }

    TEST_F(TodoSessionTest, TheHistoryOfAnEntryIsReadWithoutTouchingTheStateOrTheRows) {
        _store->SetEntries(R"([{"id": "a-one", "title": "First", "version": 4}])");
        _store->SetEvents(R"([{"at": "2026-12-15T10:00:00+00:00", "actor": "x", "kind": "update", "data": {"a": 1}}, {"at": "2026-12-15T11:00:00+00:00", "actor": "y", "kind": "plan"}])");
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const uint32_t version = Session().GetVersion();

        ASSERT_TRUE(Session().RequestEvents("a-one"));
        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::Loading);
        EXPECT_EQ(Session().GetEventsId(), "a-one");
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        Session().Update();

        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::Ready);
        ASSERT_EQ(Session().GetEvents().size(), 2U);
        EXPECT_EQ(Session().GetEvents()[0].actor, "x");
        EXPECT_EQ(Session().GetEvents()[1].kind, "plan");
        EXPECT_EQ(Session().GetEventsVersion(), 4);
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetVersion(), version);
        EXPECT_EQ(_store->GetSeen().back().path, "/api/v1/entries/a-one/events");
        _store->ExpectTokenOnlyWhereItBelongs();
    }

    TEST_F(TodoSessionTest, AHistoryTheStoreRefusesFailsWithItsWordsAndLeavesTheStateAlone) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->SetEvents(R"({"detail": "no such entry"})", 404);

        ASSERT_TRUE(Session().RequestEvents("a-one"));
        Session().Update();

        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::Failed);
        EXPECT_TRUE(Session().GetEventsText().find("no such entry") != String::npos) << Session().GetEventsText();
        EXPECT_TRUE(Session().GetEvents().empty());
        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetEntries().size(), 2U);
    }

    TEST_F(TodoSessionTest, AHistoryThatDoesNotArriveOrIsNotUnderstoodFails) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->SetOffline(true);
        ASSERT_TRUE(Session().RequestEvents("a-one"));
        Session().Update();
        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::Failed);
        EXPECT_FALSE(Session().GetEventsText().empty());
        EXPECT_EQ(Session().GetState(), TodoState::Ready);

        _store->SetOffline(false);
        _store->SetEvents("<html>a proxy's page</html>");
        ASSERT_TRUE(Session().RequestEvents("a-one"));
        Session().Update();
        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::Failed);
        EXPECT_TRUE(Session().GetEventsText().find("proxy") == String::npos) << "the body is never shown";
    }

    TEST_F(TodoSessionTest, AHistoryIsAskedOnlyWhenNothingIsInFlight) {
        EXPECT_FALSE(Session().RequestEvents("a-one")) << "no sign-in";
        ASSERT_NO_FATAL_FAILURE(SignIn());
        EXPECT_FALSE(Session().RequestEvents(""));
        _store->Hold(true);
        Session().Refresh();

        EXPECT_FALSE(Session().RequestEvents("a-one"));
        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::None);
        EXPECT_EQ(_store->GetSeen().size(), 1U);
    }

    TEST_F(TodoSessionTest, AnIdIsEncodedAsOnePathSegment) {
        ASSERT_NO_FATAL_FAILURE(SignIn());

        ASSERT_TRUE(Session().RequestEvents("a/b c?d#e"));
        Session().Update();
        EXPECT_EQ(_store->GetSeen().back().path, "/api/v1/entries/a%2Fb%20c%3Fd%23e/events");

        ASSERT_TRUE(Session().RequestEvents("x-1.2_3~\xC3\xA9"));
        Session().Update();
        EXPECT_EQ(_store->GetSeen().back().path, "/api/v1/entries/x-1.2_3~%C3%A9/events");
    }

    TEST_F(TodoSessionTest, TheLateReplyOfAHistoryDroppedBySignInIsIgnored) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        _store->AnswerAfterCancel();
        _store->Hold(true);
        ASSERT_TRUE(Session().RequestEvents("a-one"));

        Session().ReloadSignIn();
        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::None);
        EXPECT_TRUE(Session().GetEventsId().empty());
        _store->Hold(false);
        _store->Deliver();
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::None);
        EXPECT_TRUE(Session().GetEvents().empty());
    }

    TEST_F(TodoSessionTest, ARefreshDuringAHistoryReadRunsAfterIt) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());
        const size_t asked = _store->GetSeen().size();
        _store->Hold(true);
        ASSERT_TRUE(Session().RequestEvents("a-one"));
        Session().Refresh();
        _store->Hold(false);
        _store->Deliver();
        Session().Update();

        EXPECT_EQ(Session().GetEventsState(), TodoEventsState::Ready);
        EXPECT_EQ(_store->GetSeen().size(), asked + 4);
    }

    TEST_F(TodoSessionTest, TheNullTransportAnswersOffline) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        Session().SetTransport(MakeUnique<NullTodoTransport>());

        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        EXPECT_EQ(Session().GetState(), TodoState::Offline);
        EXPECT_TRUE(Session().GetStatusText().find("no sockets") != String::npos) << Session().GetStatusText();
    }

    TEST_F(TodoSessionTest, AFrameWithNothingInFlightAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ASSERT_NO_FATAL_FAILURE(RefreshAndSettle());

        ExpectNoAllocations([] {
            for (int frame = 0; frame < 8; ++frame) {
                Session().Update();
            }
        });
    }

    TEST_F(TodoSessionTest, ASignInRunsToAFileAndTheFirstRequestAfterItCarriesTheNewToken) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());
        EXPECT_TRUE(Session().IsBusy());
        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
        EXPECT_EQ(Session().GetSignIn().GetCode(), kTodoTestCode);
        EXPECT_EQ(Session().GetSignIn().GetPage(), kTodoTestPage);
        EXPECT_TRUE(Session().GetSignIn().ShouldOpenPage());
        ASSERT_EQ(_store->GetSeen().size(), 1U);
        EXPECT_EQ(_store->GetSeen()[0].path, kTodoLoginStartPath);
        EXPECT_EQ(_store->GetSeen()[0].address, kAddress);
        EXPECT_EQ(_store->GetSeen()[0].method, TodoMethod::Post);
        EXPECT_NE(StringView(_store->GetSeen()[0].body).find(kTodoSignInHostLabel), StringView::npos);

        PollOnce();
        ASSERT_EQ(_store->GetSeen().size(), 2U);
        EXPECT_EQ(_store->GetSeen()[1].path, kTodoLoginPollPath);
        EXPECT_NE(StringView(_store->GetSeen()[1].body).find(kTodoTestSecret), StringView::npos);
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Waiting) << "pending goes on waiting";

        _store->PushLoginPoll(200, TodoFakeTransport::AllowedBody());
        Tick(kSignInInterval);
        _store->Hold(true);
        Session().Update();
        EXPECT_EQ(Session().GetState(), TodoState::Loading);
        EXPECT_TRUE(Session().IsBusy()) << "the refresh after the sign-in is on its way";
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Done);
        const auto read = ReadTodoLogin(User());
        ASSERT_TRUE(read.has_value() && read->has_value());
        EXPECT_TRUE(IsPrivateFile((User() / kTodoLoginFile).View()));
        EXPECT_EQ((*read)->url, kAddress);
        EXPECT_EQ((*read)->name, kTodoTestPerson);
        EXPECT_EQ((*read)->token.Reveal(), kTodoTestToken);
        _store->Hold(false);
        _store->Deliver();
        Session().Update();

        EXPECT_EQ(Session().GetState(), TodoState::Ready);
        EXPECT_EQ(Session().GetPersonName(), kTodoTestPerson);
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Done);
        EXPECT_FALSE(Session().IsBusy());
        EXPECT_EQ(Session().GetEntries().size(), 2U);
        EXPECT_TRUE(_store->GetSeen()[3].carriedToken) << "the request after the sign-in carries the new token";
        _store->ExpectTokenOnlyWhereItBelongs();
        ExpectNothingShowsASecret();
    }

    TEST_F(TodoSessionTest, PollsAreSpacedByTheIntervalOfTheAnswer) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());

        Tick(kSignInInterval - 1);
        EXPECT_EQ(_store->GetSeen().size(), 1U) << "not due yet";
        Tick(1);
        EXPECT_EQ(_store->GetSeen().size(), 2U);
        Session().Update();
        Tick(kSignInInterval - 1);
        EXPECT_EQ(_store->GetSeen().size(), 2U) << "the interval counts from the answer";
        Tick(1);
        EXPECT_EQ(_store->GetSeen().size(), 3U);
        EXPECT_EQ(_store->CountPath(kTodoLoginPollPath), 2U);
    }

    TEST_F(TodoSessionTest, ACodeThatLivesOutIsFailedWithoutAnotherPoll) {
        _store->SetLoginStart(200, Format(R"({{"url": "{}", "code": "{}", "secret": "{}", "expiresIn": 30, "interval": 10}})", kTodoTestPage, kTodoTestCode, kTodoTestSecret));
        ASSERT_NO_FATAL_FAILURE(StartFlow());

        PollWith(10);
        PollWith(10);
        const size_t asked = _store->GetSeen().size();
        Tick(10);

        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Failed);
        EXPECT_NE(Session().GetSignIn().GetText().find("expired"), String::npos) << Session().GetSignIn().GetText();
        EXPECT_EQ(_store->GetSeen().size(), asked);
        EXPECT_FALSE(Session().IsBusy());
        ExpectNothingShowsASecret();
    }

    TEST_F(TodoSessionTest, CancelEndsAFlowThatWaitsAndNothingIsPolledAfterIt) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());

        Session().CancelSignIn();

        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Cancelled);
        EXPECT_FALSE(Session().IsBusy());
        Tick(100);
        EXPECT_EQ(_store->GetSeen().size(), 1U);
        EXPECT_TRUE(Session().GetSignIn().GetCode().empty());
    }

    TEST_F(TodoSessionTest, AnAnswerThatComesAfterACancelIsDroppedAndWritesNoFile) {
        _store->AnswerAfterCancel();
        ASSERT_NO_FATAL_FAILURE(StartFlow());
        _store->PushLoginPoll(200, TodoFakeTransport::AllowedBody());
        _store->Hold(true);
        Tick(kSignInInterval);
        ASSERT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Polling);

        Session().CancelSignIn();
        _store->Hold(false);
        _store->Deliver();
        Session().Update();

        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Cancelled);
        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
        EXPECT_FALSE(ReadTodoLogin(User()).value_or(std::nullopt).has_value());
        EXPECT_GE(_store->GetCancels(), 1);

        ASSERT_NO_FATAL_FAILURE(StartFlow());
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Waiting) << "the late answer of the first flow is not the second's";
    }

    TEST_F(TodoSessionTest, ASwappedTransportOrAReloadEndsTheFlow) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());
        Session().SetTransport(MakeUnique<TodoFakeTransport>());
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Cancelled);
        EXPECT_FALSE(Session().IsBusy());

        _store = nullptr;
        auto second = MakeUnique<TodoFakeTransport>();
        _store = second.get();
        Session().SetTransport(std::move(second));
        _store->Hold(true);
        ASSERT_TRUE(Session().StartSignIn(kAddress).has_value());
        Session().ReloadSignIn();
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Cancelled) << "a flow in its first request ends too";
        EXPECT_FALSE(Session().IsBusy());
        EXPECT_GE(_store->GetCancels(), 1);
    }

    TEST_F(TodoSessionTest, AStartTheStoreRefusesOrDoesNotAnswerEndsTheFlowWithItsWords) {
        _store->SetLoginStart(403, R"({"detail": "sign-in is off here"})");
        ASSERT_TRUE(Session().StartSignIn(kAddress).has_value());
        Session().Update();
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Failed);
        EXPECT_NE(Session().GetSignIn().GetText().find("sign-in is off here"), String::npos) << Session().GetSignIn().GetText();
        EXPECT_FALSE(Session().IsBusy());

        _store->SetLoginStart(500, "<html>Bad gateway</html>");
        ASSERT_TRUE(Session().StartSignIn(kAddress).has_value());
        Session().Update();
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Failed);
        EXPECT_NE(Session().GetSignIn().GetText().find("500"), String::npos) << Session().GetSignIn().GetText();
        EXPECT_EQ(Session().GetSignIn().GetText().find("html"), String::npos);

        _store->SetOffline(true);
        ASSERT_TRUE(Session().StartSignIn(kAddress).has_value());
        Session().Update();
        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Failed);
        EXPECT_NE(Session().GetSignIn().GetText().find("no connection"), String::npos) << Session().GetSignIn().GetText();
        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
    }

    TEST_F(TodoSessionTest, APollTheStoreRefusesEndsTheFlowAndWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());
        _store->PushLoginPoll(410, R"({"detail": "the code is gone"})");

        PollOnce();

        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Failed);
        EXPECT_NE(Session().GetSignIn().GetText().find("the code is gone"), String::npos);
        EXPECT_FALSE(Session().IsBusy());
        EXPECT_FALSE(ReadTodoLogin(User()).value_or(std::nullopt).has_value());
        ExpectNothingShowsASecret();
    }

    TEST_F(TodoSessionTest, ATokenThatCannotBeWrittenIsTheEndOfTheFlowAndNoSignIn) {
        const String blocker = _folder.PathOf("not-a-folder");
        WriteFile(Path(blocker), "x");
        Session().SetUserDirectory(Path(blocker));
        ASSERT_NO_FATAL_FAILURE(StartFlow());
        _store->PushLoginPoll(200, TodoFakeTransport::AllowedBody());

        PollOnce();

        EXPECT_EQ(Session().GetSignIn().GetPhase(), TodoSignInPhase::Failed);
        EXPECT_NE(Session().GetSignIn().GetText().find("could not be saved"), String::npos) << Session().GetSignIn().GetText();
        EXPECT_EQ(Session().GetState(), TodoState::NoSignIn);
        EXPECT_FALSE(Session().IsBusy());
        EXPECT_EQ(_store->CountPath("/api/v1/areas"), 0U);
        ExpectNothingShowsASecret();
    }

    TEST_F(TodoSessionTest, StartingIsRefusedBeforeAnyRequestWhenItCannotWork) {
        EXPECT_FALSE(Session().StartSignIn("https://todo.example.org/app").has_value()) << "an address with a path";
        EXPECT_FALSE(Session().StartSignIn("http://todo.example.org").has_value()) << "plain http to another host";
        EXPECT_FALSE(Session().StartSignIn("").has_value());
        EXPECT_TRUE(_store->GetSeen().empty());
        EXPECT_FALSE(Session().IsBusy());

        ASSERT_TRUE(WritePrivateFile((User() / kTodoLoginFile).View(), "{\"url\": \"http://todo.example.org\", \"token\": \"x\"}").has_value());
        const auto unusable = Session().StartSignIn(kAddress);
        ASSERT_FALSE(unusable.has_value());
        EXPECT_NE(StringView(unusable.error()).find(kTodoLoginFile), StringView::npos) << "the reader's sentence names the file";
        EXPECT_TRUE(_store->GetSeen().empty());
    }

    TEST_F(TodoSessionTest, StartingIsRefusedWhileSignedInOrWhileAFlowRuns) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());
        EXPECT_FALSE(Session().StartSignIn(kAddress).has_value());
        EXPECT_EQ(_store->CountPath(kTodoLoginStartPath), 1U);
        Session().CancelSignIn();

        ASSERT_NO_FATAL_FAILURE(SignIn());
        const size_t asked = _store->GetSeen().size();
        EXPECT_FALSE(Session().StartSignIn(kAddress).has_value());
        EXPECT_EQ(_store->GetSeen().size(), asked);

        Session().Refresh();
        EXPECT_FALSE(Session().StartSignIn(kAddress).has_value()) << "a request is on its way";
    }

    TEST_F(TodoSessionTest, AWaitingFlowAllocatesNothingInAFrameThatPollsNothing) {
        ASSERT_NO_FATAL_FAILURE(StartFlow());

        ExpectNoAllocations([] {
            for (int frame = 0; frame < 8; ++frame) {
                Session().Update();
            }
        });
    }

#if BE_WITH_REMOTE_CONTROL

    namespace {

        /// A server of one connection on a loopback port: reads the head of the request, answers it or says nothing
        class OneConnectionServer {
        public:
            explicit OneConnectionServer(String answer) : _answer(std::move(answer)) {
                auto listener = Socket::Listen(0);
                EXPECT_TRUE(listener.has_value());
                if (listener) {
                    _listener = std::move(*listener);
                }
                _thread = std::thread([this] { Serve(); });
            }

            ~OneConnectionServer() {
                Join();
            }

            [[nodiscard]] String Address() const {
                return Format("http://127.0.0.1:{}", _listener.GetLocalPort());
            }

            [[nodiscard]] bool Accepted() const {
                return _accepted;
            }

            /// The request head the client sent
            String Head() {
                Join();
                return _head;
            }

        private:
            void Serve() {
                Optional<Socket> peer;
                WaitUntil([&] {
                    auto accepted = _listener.Accept(std::chrono::milliseconds(20));
                    if (accepted) {
                        peer = std::move(*accepted);
                    }
                    return peer.has_value() || _stop;
                });
                if (!peer) {
                    return;
                }
                _accepted = true;
                peer->SetReceiveTimeout(std::chrono::milliseconds(20));
                Array<uint8_t, 2048> chunk;
                bool ended = false;
                WaitUntil([&] {
                    if (_head.find("\r\n\r\n") != String::npos) {
                        return true;
                    }
                    const auto received = peer->Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                    if (received) {
                        _head.append(reinterpret_cast<const char*>(chunk.data()), *received);
                    } else if (received.error() != SocketError::TimedOut) {
                        ended = true;
                    }
                    return ended || _stop;
                });
                if (!_answer.empty() && !ended) {
                    EXPECT_TRUE(peer->SendAll(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(_answer.data()), _answer.size())));
                }
                WaitUntil([&] {
                    const auto received = peer->Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                    return (!received && received.error() != SocketError::TimedOut) || _stop;
                });
                peer->Close();
            }

            void Join() {
                _stop = true;
                if (_thread.joinable()) {
                    _thread.join();
                }
            }

            Socket _listener;
            String _answer;
            String _head;
            std::atomic<bool> _stop{false};
            std::atomic<bool> _accepted{false};
            std::thread _thread;
        };

        TodoRequest MakeRequest(StringView address, uint32_t tag) {
            TodoRequest request;
            request.tag = tag;
            request.address = String(address);
            request.token = TodoSecret(String(kTodoTestToken));
            request.path = "/api/v1/areas";
            return request;
        }

        Optional<TodoReply> WaitForReply(ITodoTransport& transport) {
            Optional<TodoReply> reply;
            WaitUntil([&] {
                reply = transport.TakeReply();
                return reply.has_value();
            });
            return reply;
        }

    }  // namespace

    TEST(HttpTodoTransportTest, AnAnswerComesBackWithItsTagAndTheRequestCarriesTheToken) {
        OneConnectionServer server("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nETag: \"r9\"\r\nContent-Length: 2\r\n\r\n[]");
        HttpTodoTransport transport;
        TodoRequest request = MakeRequest(server.Address(), 7);
        request.etag = "\"r8\"";

        transport.Start(std::move(request));

        const Optional<TodoReply> reply = WaitForReply(transport);
        ASSERT_TRUE(reply.has_value());
        EXPECT_EQ(reply->tag, 7U);
        EXPECT_EQ(reply->status, 200);
        EXPECT_EQ(reply->body, "[]");
        EXPECT_EQ(reply->etag, "\"r9\"");
        EXPECT_EQ(reply->failure, TodoFailure::None);
        const String head = server.Head();
        EXPECT_TRUE(StringView(head).starts_with("GET /api/v1/areas HTTP/1.1\r\n")) << head;
        EXPECT_TRUE(head.find(Format("Authorization: Bearer {}\r\n", kTodoTestToken)) != String::npos) << head;
        EXPECT_TRUE(head.find("If-None-Match: \"r8\"\r\n") != String::npos) << head;
    }

    TEST(HttpTodoTransportTest, ARefusedConnectionIsOfflineAndTheNextRequestIsServed) {
        String closedAddress;
        {
            auto listener = Socket::Listen(0);
            ASSERT_TRUE(listener.has_value());
            closedAddress = Format("http://127.0.0.1:{}", listener->GetLocalPort());
        }
        HttpTodoTransport transport;
        transport.Start(MakeRequest(closedAddress, 1));
        const Optional<TodoReply> refused = WaitForReply(transport);
        ASSERT_TRUE(refused.has_value());
        EXPECT_EQ(refused->failure, TodoFailure::Offline);
        EXPECT_EQ(StringView(refused->text).find(kTodoTestToken), StringView::npos);

        OneConnectionServer server("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        transport.Start(MakeRequest(server.Address(), 2));
        const Optional<TodoReply> served = WaitForReply(transport);
        ASSERT_TRUE(served.has_value());
        EXPECT_EQ(served->tag, 2U);
        EXPECT_EQ(served->status, 200);
    }

    TEST(HttpTodoTransportTest, ATokenNeverGoesToARemoteHostOverPlainHttp) {
        HttpTodoTransport transport;
        transport.Start(MakeRequest("http://store.example.org", 3));

        const Optional<TodoReply> reply = WaitForReply(transport);

        ASSERT_TRUE(reply.has_value());
        EXPECT_EQ(reply->failure, TodoFailure::Protocol);
        EXPECT_EQ(StringView(reply->text).find(kTodoTestToken), StringView::npos);
    }

    TEST(HttpTodoTransportTest, DestroyingItWithARequestInFlightReturns) {
        OneConnectionServer server("");
        {
            HttpTodoTransport transport;
            transport.Start(MakeRequest(server.Address(), 4));
            ASSERT_TRUE(WaitUntil([&] { return server.Accepted(); }));
        }
        SUCCEED();
    }

    TEST(HttpTodoTransportTest, ACancelEndsTheRequestAndTheTransportServesTheNext) {
        OneConnectionServer silent("");
        HttpTodoTransport transport;
        transport.Start(MakeRequest(silent.Address(), 5));
        ASSERT_TRUE(WaitUntil([&] { return silent.Accepted(); }));

        transport.Cancel();

        const Optional<TodoReply> cancelled = WaitForReply(transport);
        ASSERT_TRUE(cancelled.has_value());
        EXPECT_EQ(cancelled->tag, 5U);
        EXPECT_EQ(cancelled->failure, TodoFailure::Cancelled);

        OneConnectionServer server("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        transport.Start(MakeRequest(server.Address(), 6));
        const Optional<TodoReply> served = WaitForReply(transport);
        ASSERT_TRUE(served.has_value());
        EXPECT_EQ(served->tag, 6U);
        EXPECT_EQ(served->status, 200);
    }

#endif  // BE_WITH_REMOTE_CONTROL

}  // namespace BECore::Tests
