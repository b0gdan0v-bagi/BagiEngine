#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/RefCounted/New.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/TodoFakeTransport.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Todo/TodoEntriesModel.h>
#include <Widgets/Todo/TodoEvents.h>
#include <Widgets/Todo/TodoPanelModel.h>
#include <chrono>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAddress = "https://todo.example.org";
        constexpr StringView kAreas = R"([{"id": "engine", "title": "Engine"}, {"id": "chess", "title": "Chess"}, {"id": "owner", "title": "Owner"}])";
        constexpr StringView kTags = R"([{"name": "ui", "entries": 3, "live": 2}])";
        constexpr StringView kEventsA = R"([{"at": "2026-12-15T10:00:00+00:00", "actor": "ann", "kind": "update"}, {"at": "2026-12-15T11:00:00+00:00", "actor": "ann", "kind": "plan"}])";
        constexpr StringView kEventsB = R"([{"at": "2026-12-14T10:00:00+00:00", "actor": "bob", "kind": "add"}])";
        constexpr int kSettleFrames = 4;

        /// Three entries in which each filter has something to find and something to leave out
        String Entries(int versionOfFirst = 3) {
            String text = R"([
                {"id": "a-one", "title": "Fix the board", "area": "engine", "status": "open", "priority": "P1", "filedBy": "person", "inbox": true, "version": @VERSION@,
                 "tags": ["ui", "web"], "body": "The board is wrong", "statusNote": "waiting",
                 "blockedBy": [{"id": "b-two", "status": "in progress", "title": "Second"}, {"id": "zz-gone", "status": "closed", "title": "Closed one"}],
                 "context": {"node": "Root/Ball"}},
                {"id": "b-two", "title": "Mix the sound", "area": "chess", "status": "in progress", "filedBy": "chess@host", "version": 1, "tags": ["audio"],
                 "blocks": [{"id": "a-one", "status": "open", "title": "Fix the board"}], "context": {"asset": "assets/menu.ogg"}},
                {"id": "c-three", "title": "Later", "area": "owner", "status": "deferred", "version": 7}
            ])";
            const size_t at = text.find("@VERSION@");
            text.replace(at, 9, Format("{}", versionOfFirst).c_str());
            return text;
        }

        double gNow = 0.0;

        double FakeNow() {
            return gNow;
        }

        String gOpenedUrl;
        String gOpenerAnswer;
        int gOpens = 0;

        String RecordOpener(StringView url) {
            gOpenedUrl = String(url);
            ++gOpens;
            return gOpenerAnswer;
        }

        Vector<String> Ids(const TodoEntriesView& view) {
            Vector<String> ids;
            for (const TodoEntryRow& row : view.rows) {
                ids.push_back(row.id);
            }
            return ids;
        }

        using IdList = Vector<String>;

        /// What the Terminal would see of the Start agent button
        class StartAgentRecorder : public SubscriptionHolder {
        public:
            StartAgentRecorder() {
                Subscribe<TodoStartAgentRequestEvent, &StartAgentRecorder::OnRequest>(this);
            }

            void OnRequest(const TodoStartAgentRequestEvent& event) {
                ids.push_back(event.entryId);
            }

            Vector<String> ids;
        };

        class TodoEntriesModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                gNow = 100.0;
                gOpenedUrl.clear();
                gOpenerAnswer.clear();
                gOpens = 0;
                TodoSession::DestroyInstance();
                auto store = MakeUnique<TodoFakeTransport>();
                _store = store.get();
                _store->SetAreas(String(kAreas));
                _store->SetTags(String(kTags));
                _store->SetEntries(Entries());
                _store->SetEvents(String(kEventsA));
                TodoSession::GetInstance().SetTransport(std::move(store));
                TodoSession::GetInstance().SetUserDirectory(User());
                _hostHandle = SceneEditorHostRegistry::GetInstance().Register(_host);
            }

            void TearDown() override {
                _model.Reset();
                _hostHandle.Reset();
                TodoSession::DestroyInstance();
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            Path Signal() const {
                return Path(_folder.PathOf("changed.json"));
            }

            void SignIn() {
                TodoLogin login;
                login.url = String(kAddress);
                login.token = TodoSecret(String(kTodoTestToken));
                login.name = "Person";
                ASSERT_TRUE(WriteTodoLogin(User(), login).has_value());
                TodoSession::GetInstance().ReloadSignIn();
            }

            IntrusivePtr<TodoEntriesModel> MakeModel() {
                auto model = New<TodoEntriesModel>();
                model->SetClock(&FakeNow);
                model->SetChangedFile(Signal());
                model->SetUrlOpener(&RecordOpener);
                model->Initialize();
                return model;
            }

            /// A signed-in, open panel that has read the store
            void Open() {
                ASSERT_NO_FATAL_FAILURE(SignIn());
                _model = MakeModel();
                _model->OnOpenChanged(true);
                TodoSession::GetInstance().Refresh();
                Settle();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    _model->Update();
                }
            }

            /// @p seconds pass in steps of one, each a frame
            void Wait(double seconds) {
                for (double passed = 0.0; passed < seconds; passed += 1.0) {
                    gNow += 1.0;
                    _model->Update();
                }
            }

            TodoEntriesView& View() {
                return const_cast<TodoEntriesView&>(_model->GetView());
            }

            bool Run(PoolString command, StringView argument = {}) {
                return _model->RunCommand(command.ToStringView(), argument);
            }

            void Select(StringView id) {
                Run(EditorCommandIds::kTodoEntriesSelect, id);
                Settle();
            }

            /// The requests for the entries list (a refresh's or a poll's), not an entry's history
            size_t ListRequests() const {
                size_t count = 0;
                for (const TodoFakeTransport::Seen& seen : _store->GetSeen()) {
                    count += StringView(seen.path).starts_with("/api/v1/entries?") ? 1 : 0;
                }
                return count;
            }

            size_t HistoryRequests() const {
                size_t count = 0;
                for (const TodoFakeTransport::Seen& seen : _store->GetSeen()) {
                    count += StringView(seen.path).ends_with("/events") ? 1 : 0;
                }
                return count;
            }

            void Touch(int seconds) {
                WriteFile(Signal(), "{}");
                SetWriteTime(Signal(), std::chrono::seconds(seconds));
            }

            TestTempFolder _folder{"BagiTodoEntriesModelTest"};
            TodoFakeTransport* _store = nullptr;
            ProbeSceneEditorHost _host;
            SceneEditorHostHandle _hostHandle;
            IntrusivePtr<TodoEntriesModel> _model;
        };

    }  // namespace

    TEST_F(TodoEntriesModelTest, TheListShowsTheStoresEntriesInItsOrderWithTheirMarks) {
        Open();
        const TodoEntriesView& view = View();
        EXPECT_EQ(Ids(view), (IdList{"a-one", "b-two", "c-three"}));
        EXPECT_EQ(view.countText, "3 of 3");
        EXPECT_FALSE(view.rows.empty());
        EXPECT_TRUE(view.emptyText.empty());
        EXPECT_EQ(view.rows[0].status, "open P1 inbox");
        EXPECT_EQ(view.rows[0].style, PanelTextStyle::Warning);
        EXPECT_EQ(view.rows[2].style, PanelTextStyle::Disabled);
        EXPECT_EQ(view.rows[1].style, PanelTextStyle::Normal);
        EXPECT_EQ(view.areaItems, (Vector<String>{"All areas", "engine", "chess", "owner"}));
        EXPECT_EQ(view.tagItems, (Vector<String>{"Any tag", "audio", "ui", "web"}));
        EXPECT_EQ(view.statusItems.front(), "Any status");
    }

    TEST_F(TodoEntriesModelTest, EachFilterNarrowsTheListAndClearBringsItBack) {
        Open();
        View().search = "SOUND";
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"b-two"}));
        EXPECT_EQ(View().countText, "1 of 3");
        View().search = "no such text";
        Settle();
        EXPECT_TRUE(View().rows.empty());
        EXPECT_EQ(View().emptyText, "No entry matches the filters");
        Run(EditorCommandIds::kTodoEntriesClearFilters);
        Settle();
        EXPECT_EQ(View().rows.size(), 3U);

        View().mine = true;
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"a-one"})) << "the store's `person` is the signed-in `Person`";
        View().mine = false;

        View().status = "Inbox";
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"a-one"}));
        View().status = "In progress";
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"b-two"}));
        View().status = "Any status";

        View().areaFilter = "owner";
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"c-three"}));
        View().areaFilter = "All areas";

        View().tag = "ui";
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"a-one"}));

        View().mine = true;
        View().areaFilter = "chess";
        Settle();
        EXPECT_TRUE(View().rows.empty()) << "the filters are together";

        Run(EditorCommandIds::kTodoEntriesClearFilters);
        Settle();
        EXPECT_EQ(View().rows.size(), 3U);
        EXPECT_EQ(View().areaFilter, "All areas");
        EXPECT_EQ(View().tag, "Any tag");
        EXPECT_EQ(View().status, "Any status");
        EXPECT_FALSE(View().mine);
    }

    TEST_F(TodoEntriesModelTest, AboutHereFollowsTheSelectedNodeAndAssetAndIsOffWhenNeitherIsKnown) {
        Open();
        EXPECT_TRUE(View().aboutText.empty());
        View().aboutHere = true;
        Settle();
        EXPECT_FALSE(View().aboutHere) << "nothing to match: the tick is taken back, so no row is hidden by it";
        EXPECT_EQ(View().rows.size(), 3U);

        AssetSelectedEvent::Emit("assets/menu.ogg"_intern);
        Settle();
        EXPECT_FALSE(View().aboutText.empty());
        EXPECT_EQ(View().aboutText, "asset assets/menu.ogg");
        View().aboutHere = true;
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"b-two"}));

        SceneSelectedNode node;
        node.path = "Root/Ball";
        _host.selection.nodes.push_back(node);
        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        Settle();
        EXPECT_EQ(View().aboutText, "node Root/Ball, asset assets/menu.ogg");
        EXPECT_EQ(Ids(View()), (IdList{"a-one", "b-two"}));

        _host.selection.nodes.clear();
        AssetSelectedEvent::Emit(PoolString());
        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        Settle();
        EXPECT_TRUE(View().aboutText.empty());
        EXPECT_FALSE(View().aboutHere);
    }

    TEST_F(TodoEntriesModelTest, TheCardShowsTheSelectedEntryWithItsLinks) {
        Open();
        EXPECT_FALSE(View().hasCard);
        Select("a-one");
        const TodoEntriesView& view = View();
        EXPECT_TRUE(view.hasCard);
        EXPECT_EQ(view.cardId, "a-one");
        EXPECT_EQ(view.cardTitle, "Fix the board");
        EXPECT_EQ(view.cardTags, "ui, web");
        EXPECT_EQ(view.cardBody, "The board is wrong");
        EXPECT_TRUE(view.hasNote);
        EXPECT_EQ(view.cardNote, "waiting");
        EXPECT_TRUE(view.hasContext);
        EXPECT_NE(view.cardContext.find("Root/Ball"), String::npos);
        EXPECT_NE(view.cardFacts.find("filed by person"), String::npos);
        ASSERT_EQ(view.blockedBy.size(), 2U);
        EXPECT_FALSE(view.blockedBy.empty());
        EXPECT_TRUE(view.blocks.empty());
        EXPECT_EQ(view.blockedBy[0].id, "b-two");
        EXPECT_TRUE(view.blockedBy[0].canOpen);
        EXPECT_FALSE(view.blockedBy[1].canOpen) << "a closed entry is not in the list";
        EXPECT_TRUE(view.rows[0].selected);
        EXPECT_FALSE(view.rows[1].selected);

        Select("c-three");
        EXPECT_FALSE(View().hasNote);
        EXPECT_FALSE(View().hasContext);
        EXPECT_TRUE(View().blockedBy.empty());
        EXPECT_TRUE(View().canOpenDashboard);
    }

    TEST_F(TodoEntriesModelTest, SelectingAnUnknownIdDoesNothingAndTheSelectionSurvivesFiltersAndPolls) {
        Open();
        Select("a-one");
        Select("nobody");
        EXPECT_EQ(View().cardId, "a-one");

        View().search = "sound";
        Settle();
        EXPECT_EQ(View().cardId, "a-one") << "the card stays while the filter hides its row";
        View().search.clear();
        _store->SetEntries(Entries(4));
        TodoSession::GetInstance().Refresh();
        Settle();
        EXPECT_EQ(View().cardId, "a-one");
        EXPECT_TRUE(View().rows[0].selected);
    }

    TEST_F(TodoEntriesModelTest, AnEntryThatLeavesTheListClearsTheCardAndSaysSo) {
        Open();
        Select("b-two");
        _store->SetEntries(R"([{"id": "a-one", "title": "Fix the board", "area": "engine", "status": "open"}])");
        TodoSession::GetInstance().Refresh();
        Settle();
        EXPECT_FALSE(View().hasCard);
        EXPECT_FALSE(View().goneText.empty());
        EXPECT_NE(View().goneText.find("b-two"), String::npos);
        Select("a-one");
        EXPECT_TRUE(View().goneText.empty());
        EXPECT_TRUE(View().hasCard);
    }

    TEST_F(TodoEntriesModelTest, TheHistoryIsAskedOncePerSelectionAndAgainWhenTheEntryMoved) {
        Open();
        EXPECT_EQ(HistoryRequests(), 0U);
        Select("a-one");
        Settle();
        EXPECT_EQ(HistoryRequests(), 1U);
        ASSERT_EQ(View().history.size(), 2U);
        EXPECT_EQ(View().history[0].kind, "plan") << "newest first";
        EXPECT_EQ(View().history[1].kind, "update");
        EXPECT_TRUE(View().historyText.empty());

        Wait(5);
        EXPECT_EQ(HistoryRequests(), 1U) << "a settled card asks nothing more";

        _store->SetEntries(Entries(4));
        TodoSession::GetInstance().Refresh();
        Settle();
        EXPECT_EQ(HistoryRequests(), 2U) << "the version of the entry moved";

        Select("b-two");
        EXPECT_EQ(HistoryRequests(), 3U);
    }

    TEST_F(TodoEntriesModelTest, AHistoryThatFailsIsSaidOnceAndAskedAgainOnlyForANewVersionOrANewClick) {
        _store->SetEvents(R"({"detail": "No access"})", 403);
        Open();
        Select("a-one");
        EXPECT_EQ(HistoryRequests(), 1U);
        EXPECT_FALSE(View().historyText.empty());
        EXPECT_NE(View().historyText.find("No access"), String::npos);
        EXPECT_TRUE(View().history.empty());
        EXPECT_EQ(TodoSession::GetInstance().GetState(), TodoState::Ready) << "a history that fails is no offline store";

        Wait(10);
        EXPECT_EQ(HistoryRequests(), 1U) << "no loop of requests";

        Select("a-one");
        EXPECT_EQ(HistoryRequests(), 2U) << "the person selects the row again";

        _store->SetEvents(String(kEventsA));
        _store->SetEntries(Entries(5));
        TodoSession::GetInstance().Refresh();
        Settle();
        EXPECT_EQ(HistoryRequests(), 3U);
        EXPECT_TRUE(View().historyText.empty());
        EXPECT_EQ(View().history.size(), 2U);
    }

    TEST_F(TodoEntriesModelTest, TheHistoryOfAnEntryIsNeverShownOnAnotherEntrysCard) {
        Open();
        _store->Hold(true);
        Select("a-one");
        EXPECT_EQ(HistoryRequests(), 1U);
        EXPECT_FALSE(View().historyText.empty()) << "loading";
        Select("b-two");
        EXPECT_EQ(HistoryRequests(), 1U) << "one request at a time: B waits for A's answer";

        _store->Deliver();
        _store->SetEvents(String(kEventsB));
        _store->Hold(false);
        _model->Update();
        EXPECT_TRUE(View().history.empty()) << "A's answer is not B's";
        _model->Update();
        _model->Update();
        ASSERT_EQ(View().history.size(), 1U);
        EXPECT_EQ(View().history[0].actor, "bob");
        EXPECT_EQ(HistoryRequests(), 2U);
    }

    TEST_F(TodoEntriesModelTest, ThePollComesAtThirtySecondsAndNotBefore) {
        Open();
        const size_t before = ListRequests();
        const uint32_t rebuilds = _model->GetRowRebuilds();
        const uint32_t version = TodoSession::GetInstance().GetVersion();

        Wait(kTodoPollSeconds - 2.0);
        EXPECT_EQ(ListRequests(), before);
        Wait(2.0);
        ASSERT_EQ(ListRequests(), before + 1);
        Settle();
        const TodoFakeTransport::Seen& poll = Back(_store->GetSeen());
        EXPECT_FALSE(poll.etag.empty()) << "a poll is a conditional request";
        EXPECT_EQ(TodoSession::GetInstance().GetVersion(), version) << "a 304 moves no version";
        EXPECT_EQ(_model->GetRowRebuilds(), rebuilds) << "and the rows are not made again";
        EXPECT_EQ(TodoSession::GetInstance().GetState(), TodoState::Ready);

        Wait(kTodoPollSeconds);
        EXPECT_EQ(ListRequests(), before + 2);
    }

    TEST_F(TodoEntriesModelTest, APollThatFindsANewRevisionReplacesTheRows) {
        Open();
        _store->SetEntries(R"([{"id": "z-new", "title": "Brand new", "area": "engine", "status": "open"}])");
        Wait(kTodoPollSeconds);
        Settle();
        EXPECT_EQ(Ids(View()), (IdList{"z-new"}));
        EXPECT_EQ(TodoSession::GetInstance().GetState(), TodoState::Ready);
    }

    TEST_F(TodoEntriesModelTest, TheSignalFileMakesAPollAfterTheMinimumGap) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        Open();
        const size_t before = ListRequests();
        Wait(kTodoSignalCheckSeconds);
        EXPECT_EQ(ListRequests(), before) << "an untouched file asks nothing";

        ASSERT_NO_FATAL_FAILURE(Touch(-50));
        Wait(1.0);
        EXPECT_EQ(ListRequests(), before) << "the file is looked at once per kTodoSignalCheckSeconds";
        Wait(kTodoSignalCheckSeconds);
        EXPECT_EQ(ListRequests(), before + 1);
        Wait(kTodoSignalCheckSeconds);
        EXPECT_EQ(ListRequests(), before + 1) << "told once";
    }

    TEST_F(TodoEntriesModelTest, ABurstOfSignalsIsOnePollPerMinimumGap) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        Open();
        Wait(kTodoPollSeconds);
        const size_t before = ListRequests();
        ASSERT_NO_FATAL_FAILURE(Touch(-80));
        gNow += kTodoSignalCheckSeconds;
        _model->Update();
        EXPECT_EQ(ListRequests(), before + 1);
        ASSERT_NO_FATAL_FAILURE(Touch(-60));
        gNow += kTodoSignalCheckSeconds;
        _model->Update();
        EXPECT_EQ(ListRequests(), before + 2) << "the gap is the same as the signal's look";
        EXPECT_GE(kTodoSignalCheckSeconds, kTodoMinPollGapSeconds);
    }

    TEST_F(TodoEntriesModelTest, NothingIsPolledWhileClosedUnsignedRefusedLoadingOrBusy) {
        Open();
        Wait(kTodoPollSeconds);
        const size_t afterFirstPoll = ListRequests();

        _model->OnOpenChanged(false);
        Wait(3 * kTodoPollSeconds);
        EXPECT_EQ(ListRequests(), afterFirstPoll) << "a closed panel";
        _model->OnOpenChanged(true);

        _store->Hold(true);
        TodoSession::GetInstance().Refresh();
        _model->Update();
        EXPECT_EQ(TodoSession::GetInstance().GetState(), TodoState::Loading);
        const size_t asked = _store->GetSeen().size();
        Wait(3 * kTodoPollSeconds);
        EXPECT_EQ(_store->GetSeen().size(), asked) << "a refresh in flight";
        _store->Hold(false);
        _store->Deliver();
        Settle();

        _store->SetGetStatus(403, R"({"detail": "no"})");
        TodoSession::GetInstance().Refresh();
        Settle();
        ASSERT_EQ(TodoSession::GetInstance().GetState(), TodoState::Refused);
        const size_t refusedAt = _store->GetSeen().size();
        Wait(3 * kTodoPollSeconds);
        EXPECT_EQ(_store->GetSeen().size(), refusedAt) << "a refused store is not asked again by the clock";
    }

    TEST_F(TodoEntriesModelTest, WithoutASignInThereIsNoRequestAndTheListSaysSo) {
        _model = MakeModel();
        _model->OnOpenChanged(true);
        Wait(3 * kTodoPollSeconds);
        EXPECT_TRUE(_store->GetSeen().empty());
        EXPECT_TRUE(View().rows.empty());
        EXPECT_EQ(View().emptyText, "Sign in to read the entries");
    }

    TEST_F(TodoEntriesModelTest, AnOfflineStoreIsPolledAndComesBack) {
        Open();
        _store->SetOffline(true);
        Wait(kTodoPollSeconds);
        Settle();
        ASSERT_EQ(TodoSession::GetInstance().GetState(), TodoState::Offline);
        EXPECT_EQ(View().rows.size(), 3U) << "the rows of the last answer stay";
        _store->SetOffline(false);
        Wait(kTodoPollSeconds);
        Settle();
        EXPECT_EQ(TodoSession::GetInstance().GetState(), TodoState::Ready);
    }

    TEST_F(TodoEntriesModelTest, ASettledFrameRequestsAndRebuildsNothing) {
        Open();
        Select("a-one");
        Settle();
        const size_t asked = _store->GetSeen().size();
        const uint32_t rebuilds = _model->GetRowRebuilds();
        for (int i = 0; i < 20; ++i) {
            _model->Update();
        }
        EXPECT_EQ(_store->GetSeen().size(), asked);
        EXPECT_EQ(_model->GetRowRebuilds(), rebuilds);
    }

    TEST_F(TodoEntriesModelTest, ASettledFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Touch(-100));
        Open();
        Select("a-one");
        View().search = "board";
        Settle();
        ExpectNoAllocations([&] {
            for (int i = 0; i < 10; ++i) {
                _model->Update();
            }
        });
    }

    TEST_F(TodoEntriesModelTest, TheDashboardOpensTheSelectedEntrysAreaAndAFailureIsTheNotice) {
        Open();
        Run(EditorCommandIds::kTodoEntriesOpenDashboard);
        EXPECT_EQ(gOpenedUrl, "https://todo.example.org/app/roadmap");
        EXPECT_TRUE(View().notice.empty());

        Select("b-two");
        Run(EditorCommandIds::kTodoEntriesOpenDashboard);
        EXPECT_EQ(gOpenedUrl, "https://todo.example.org/app/roadmap?area=chess");

        gOpenerAnswer = "The page could not be opened: no browser";
        Run(EditorCommandIds::kTodoEntriesOpenDashboard);
        EXPECT_FALSE(View().notice.empty());
        EXPECT_EQ(View().notice, gOpenerAnswer);
        gOpenerAnswer.clear();
        Run(EditorCommandIds::kTodoEntriesOpenDashboard);
        EXPECT_TRUE(View().notice.empty()) << "the next command clears it";
        EXPECT_EQ(gOpens, 4);
    }

    TEST_F(TodoEntriesModelTest, TheCommandsAreTheModelsAndRunOnlyWhileTheTabIsOpen) {
        Open();
        EXPECT_FALSE(Run(EditorCommandIds::kTodoRefresh)) << "the refresh button belongs to the form's model";
        _model->OnOpenChanged(false);
        EXPECT_TRUE(Run(EditorCommandIds::kTodoEntriesSelect, "a-one"));
        EXPECT_TRUE(Run(EditorCommandIds::kTodoEntriesOpenDashboard));
        _model->Update();
        EXPECT_FALSE(View().hasCard);
        EXPECT_EQ(gOpens, 0);
    }

    TEST_F(TodoEntriesModelTest, StartAgentAsksTheTerminalForATabOfTheSelectedEntry) {
        Open();
        StartAgentRecorder recorder;
        EXPECT_TRUE(Run(EditorCommandIds::kTodoEntriesStartAgent));
        EXPECT_TRUE(recorder.ids.empty()) << "no card, no request";

        Select("b-two");
        ASSERT_TRUE(View().hasCard);
        EXPECT_TRUE(Run(EditorCommandIds::kTodoEntriesStartAgent));
        ASSERT_EQ(recorder.ids.size(), 1u);
        EXPECT_EQ(recorder.ids[0], "b-two");
        EXPECT_TRUE(View().notice.empty());

        Select("a-one");
        Run(EditorCommandIds::kTodoEntriesStartAgent);
        ASSERT_EQ(recorder.ids.size(), 2u);
        EXPECT_EQ(recorder.ids[1], "a-one");
    }

    TEST_F(TodoEntriesModelTest, StartAgentOfAClosedPanelEmitsNothing) {
        Open();
        Select("a-one");
        _model->OnOpenChanged(false);
        StartAgentRecorder recorder;
        EXPECT_TRUE(Run(EditorCommandIds::kTodoEntriesStartAgent)) << "the command is the model's, so it is answered";
        EXPECT_TRUE(recorder.ids.empty());
    }

    TEST_F(TodoEntriesModelTest, ASelectionOfTheSameNodeWakesNothing) {
        Open();
        SceneSelectedNode node;
        node.path = "Root/Ball";
        _host.selection.nodes.push_back(node);
        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        Settle();
        const uint32_t rebuilds = _model->GetRowRebuilds();
        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        SceneSelectionChangedEvent::Emit(nullptr, Span<SceneNode* const>());
        AssetSelectedEvent::Emit(PoolString());
        Settle();
        EXPECT_EQ(_model->GetRowRebuilds(), rebuilds);
    }

    // The panel's two models together: the form's one reads the sign-in again at every opening
    TEST_F(TodoEntriesModelTest, ClosingAndOpeningThePanelKeepsTheSelectionAndTheFilters) {
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ControlService control;
        LogHistory history{8};
        auto panel = New<TodoPanelModel>();
        panel->SetUserDirectory(User());
        panel->SetCliLoginPath(Path(_folder.PathOf("cli.json")));
        panel->SetHistory(&history);
        panel->SetControl(&control);
        panel->Initialize();
        _model = MakeModel();
        const auto open = [&](bool shown) {
            panel->OnOpenChanged(shown);
            _model->OnOpenChanged(shown);
            for (int i = 0; i < kSettleFrames; ++i) {
                panel->Update();
                _model->Update();
            }
        };
        open(true);
        View().areaFilter = "engine";
        View().tag = "ui";
        _model->Update();
        Select("a-one");
        ASSERT_TRUE(View().hasCard);

        for (const bool offline : {false, true}) {
            open(false);
            _store->SetOffline(offline);
            open(true);

            EXPECT_EQ(View().areaFilter, "engine") << offline;
            EXPECT_EQ(View().tag, "ui") << offline;
            EXPECT_TRUE(View().hasCard) << offline;
            EXPECT_EQ(View().cardId, "a-one") << offline;
            EXPECT_TRUE(View().goneText.empty()) << View().goneText;
        }
        panel.Reset();
    }

    TEST_F(TodoEntriesModelTest, AListNotReadAgainYetSaysNothingIsGoneAndDropsNoChoice) {
        Open();
        View().areaFilter = "engine";
        Select("a-one");
        // Another person's sign-in, so the rows go until the store answers
        TodoLogin login;
        login.url = String(kAddress);
        login.token = TodoSecret(String(kTodoTestToken));
        login.name = "Somebody";
        ASSERT_TRUE(WriteTodoLogin(User(), login).has_value());
        TodoSession::GetInstance().ReloadSignIn();
        Settle();

        EXPECT_TRUE(View().goneText.empty()) << View().goneText;
        EXPECT_EQ(View().areaFilter, "engine");

        TodoSession::GetInstance().Refresh();
        Settle();
        EXPECT_EQ(View().cardId, "a-one");
        EXPECT_EQ(View().areaFilter, "engine");
    }

}  // namespace BECore::Tests
