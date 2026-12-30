#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/TodoFakeTransport.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeEditorPanel.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <Events/RenderEvents.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Todo/TodoEvents.h>
#include <Widgets/Todo/TodoPanelModel.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Viewport/ViewportCapture.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kAddress = "https://todo.example.org";
        constexpr StringView kAreas = R"([{"id": "owner", "title": "Owner", "stopped": true}, {"id": "engine", "title": "Engine"}, {"id": "chess", "title": "Chess"}])";
        constexpr StringView kTags = R"([{"name": "ui", "entries": 3, "live": 2}])";
        constexpr StringView kRefusal = R"({"detail": "The id is used"})";
        constexpr int kSettleFrames = 6;
        constexpr double kStep = 1.0;

        double gNow = 0.0;

        double FakeNow() {
            return gNow;
        }

        /// What the model handed to the browser, and what the fake browser answers
        Vector<String> gOpened;
        String gOpenFailure;

        String RecordOpener(StringView url) {
            gOpened.push_back(String(url));
            return gOpenFailure;
        }

        PixelBuffer Image() {
            PixelBuffer image{2, 2, {}};
            image.rgba.resize(2 * 2 * 4);
            return image;
        }

        class TodoPanelModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                gNow = 100.0;
                gOpened.clear();
                gOpenFailure.clear();
                TodoSession::DestroyInstance();
                auto store = MakeUnique<TodoFakeTransport>();
                _store = store.get();
                _store->SetAreas(String(kAreas));
                _store->SetTags(String(kTags));
                TodoSession::GetInstance().SetTransport(std::move(store));
                TodoSession::GetInstance().SetClock(&FakeNow);
                _editorDirectory.Set(_folder.PathOf("editor").c_str());
                SetViewportCapturePicturesDirectory(Path(_folder.PathOf("pictures")));
                ResetLastViewportCapture();
                _hostHandle = SceneEditorHostRegistry::GetInstance().Register(_host);
            }

            void TearDown() override {
                _model.Reset();
                _hostHandle.Reset();
                ResetLastViewportCapture();
                SetViewportCapturePicturesDirectory({});
                TodoSession::DestroyInstance();
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            Path OutboxFile() const {
                return User() / kTodoOutboxFile;
            }

            void WriteSignIn() {
                TodoLogin login;
                login.url = String(kAddress);
                login.token = TodoSecret(String(kTodoTestToken));
                login.name = "Person";
                ASSERT_TRUE(WriteTodoLogin(User(), login).has_value());
            }

            /// Where the models look for the file `todo.py login` saves: nothing there until a case writes it, so a developer's own file never leaks in
            String CliFile() const {
                return _folder.PathOf("cli/login.json");
            }

            void WriteCliLogin(StringView url) {
                _folder.Write("cli/login.json", Format(R"({{"url": "{}", "token": "{}", "name": "Person"}})", url, kTodoTestToken));
            }

            IntrusivePtr<TodoPanelModel> MakeModel() {
                return MakeModel(_control);
            }

            IntrusivePtr<TodoPanelModel> MakeModel(ControlService& control) {
                auto model = New<TodoPanelModel>();
                model->SetCliLoginPath(Path(CliFile()));
                model->SetUserDirectory(User());
                model->SetHistory(&_history);
                model->SetControl(&control);
                model->SetClock(&FakeNow);
                model->SetUrlOpener(&RecordOpener);
                model->Initialize();
                return model;
            }

            /// A signed-in panel that is open and has read the store
            void Open() {
                WriteSignIn();
                _model = MakeModel();
                _model->OnOpenChanged(true);
                Settle();
            }

            /// The panel of a second editor over the same user folder, open and settled like the first
            IntrusivePtr<TodoPanelModel> OpenOther() {
                IntrusivePtr<TodoPanelModel> other = MakeModel(_otherControl);
                other->OnOpenChanged(true);
                for (int i = 0; i < kSettleFrames; ++i) {
                    other->Update();
                }
                return other;
            }

            /// Files an entry in @p model with no frame after it, so nothing is sent
            static void File(TodoPanelModel& model, StringView title) {
                auto& view = const_cast<TodoPanelView&>(model.GetView());
                view.title = String(title);
                view.body = "What is wrong";
                ASSERT_TRUE(model.RunCommand(PoolString(EditorCommandIds::kTodoSend).ToStringView(), {}));
                EXPECT_TRUE(view.formError.empty()) << view.formError;
            }

            /// A panel that is open with no sign-in, as a downloaded editor starts
            void OpenSignedOut() {
                _model = MakeModel();
                _model->OnOpenChanged(true);
                Settle();
            }

            /// Types the store's address and presses Sign in; the frames take the start answer
            void PressSignIn(StringView address = kAddress) {
                View().loginAddress = String(address);
                Settle();
                ASSERT_TRUE(Run(EditorCommandIds::kTodoSignIn));
                Settle();
            }

            /// No string the view shows holds the secret of the code or the token the store issues
            void ExpectNoSecretInTheView() {
                const TodoPanelView& view = _model->GetView();
                for (const String* text : {&view.stateText, &view.notice, &view.signInText, &view.signInCode, &view.signInPage, &view.formError, &view.loginAddress, &view.windowTitle}) {
                    EXPECT_FALSE(Contains(*text, kTodoTestSecret)) << *text;
                    EXPECT_FALSE(Contains(*text, kTodoTestToken)) << *text;
                }
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    _model->Update();
                }
            }

            /// @p seconds pass in steps, each one a frame
            void Wait(double seconds) {
                for (double passed = 0.0; passed < seconds; passed += kStep) {
                    gNow += kStep;
                    _model->Update();
                }
            }

            TodoPanelView& View() {
                return const_cast<TodoPanelView&>(_model->GetView());
            }

            void Fill(StringView title, StringView tags = {}) {
                View().title = String(title);
                View().body = "What is wrong";
                View().tagsText = String(tags);
            }

            bool Run(PoolString command, StringView argument = {}) {
                return _model->RunCommand(command.ToStringView(), argument);
            }

            size_t Posts() const {
                size_t count = 0;
                for (const TodoFakeTransport::Seen& seen : _store->GetSeen()) {
                    count += seen.method == TodoMethod::Post ? 1 : 0;
                }
                return count;
            }

            const TodoFakeTransport::Seen& LastPost() const {
                for (size_t i = _store->GetSeen().size(); i > 0; --i) {
                    if (_store->GetSeen()[i - 1].method == TodoMethod::Post) {
                        return _store->GetSeen()[i - 1];
                    }
                }
                ADD_FAILURE() << "no POST was made";
                return _store->GetSeen().front();
            }

            String FileText() const {
                return ReadFile(OutboxFile());
            }

            /// The send lock as a second editor takes it; none while somebody holds it
            Optional<EditorFileLock> TakeSendLock() const {
                auto lock = EditorFileLock::Acquire(User() / kTodoSendLockFile, 0);
                return lock ? Optional<EditorFileLock>(std::move(*lock)) : std::nullopt;
            }

            TestTempFolder _folder{"BagiTodoPanelModelTest"};
            ScopedEditorVariable _editorDirectory;
            TodoFakeTransport* _store = nullptr;
            LogHistory _history{16};
            ProbeSceneEditorHost _host;
            SceneEditorHostHandle _hostHandle;
            ControlService _control;
            ControlService _otherControl;
            IntrusivePtr<TodoPanelModel> _model;
        };

        struct SubmitAnswer {
            const char* name;
            /// 0: the store takes the entry and answers 201 with it
            int status;
            StringView body;
            /// What the entry is afterwards; none when it left the outbox
            Optional<TodoOutboxState> state;
        };

        void PrintTo(const SubmitAnswer& answer, std::ostream* out) {
            *out << answer.name;
        }

        /// A text leaves the outbox file only for an answer that names the stored entry
        class TodoSubmitTest : public TodoPanelModelTest, public ::testing::WithParamInterface<SubmitAnswer> {};

    }  // namespace

    TEST_P(TodoSubmitTest, TheTextLeavesTheFileOnlyForTheStoredEntry) {
        const SubmitAnswer& answer = GetParam();
        Open();
        if (answer.status != 0) {
            _store->SetPostAnswer(answer.status, String(answer.body));
        }
        File(*_model, "First waiting");
        File(*_model, "Second waiting");
        Wait(kTodoRetrySeconds * 3);

        const auto file = ReadTodoOutbox(User());
        ASSERT_TRUE(file.has_value()) << file.error();
        const Vector<TodoOutboxItem>& kept = file->outbox.Items();
        ASSERT_EQ(kept.size(), answer.state ? 2U : 0U) << FileText();
        if (!answer.state) {
            return;
        }
        EXPECT_EQ(kept[0].entry.title, "First waiting");
        EXPECT_EQ(kept[1].entry.title, "Second waiting");
        ASSERT_EQ(_model->GetOutbox().Items().size(), 2U);
        for (const TodoOutboxItem& item : _model->GetOutbox().Items()) {
            EXPECT_EQ(item.state, *answer.state) << item.entry.id;
            EXPECT_EQ(item.entry.body, "What is wrong") << item.entry.id;
        }
    }

    INSTANTIATE_TEST_SUITE_P(Answers, TodoSubmitTest,
                             ::testing::Values(SubmitAnswer{"Stored", 0, "", std::nullopt}, SubmitAnswer{"CreatedWithAnEmptyObject", 201, "{}", TodoOutboxState::Waiting},
                                               SubmitAnswer{"CreatedWithNothing", 201, "", TodoOutboxState::Waiting}, SubmitAnswer{"Conflict", 409, kRefusal, TodoOutboxState::Refused},
                                               SubmitAnswer{"ServerError", 500, "", TodoOutboxState::Waiting}, SubmitAnswer{"Unavailable", 503, "", TodoOutboxState::Waiting}),
                             [](const ::testing::TestParamInfo<SubmitAnswer>& param) { return std::string(param.param.name); });  //-NoStd: GoogleTest names a case with std::string

    TEST_F(TodoPanelModelTest, AnEntryGoesFromTheOutboxToTheStoreAndIsGone) {
        Open();
        _store->Hold(true);
        Fill("Fix the thing", "ui, fresh");
        Run(EditorCommandIds::kTodoSend);

        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_TRUE(Contains(FileText(), "fix-the-thing")) << "on disk before a request is made";
        EXPECT_TRUE(View().title.empty()) << "the form is clear after a send";

        Settle();
        EXPECT_EQ(_model->GetOutbox().Items()[0].state, TodoOutboxState::Sending);
        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_EQ(View().pending[0].status, "Sending");
        EXPECT_EQ(View().windowTitle, "Todo (1)");
        const auto sent = ParseTodoNewEntry(LastPost().body);
        ASSERT_TRUE(sent.has_value());
        EXPECT_EQ(sent->id, "fix-the-thing");
        EXPECT_EQ(sent->area, "engine");
        EXPECT_TRUE(sent->inbox);
        ASSERT_EQ(sent->tags.size(), 1U);
        EXPECT_EQ(sent->tags[0], "ui");
        ASSERT_EQ(sent->newTags.size(), 1U);
        EXPECT_EQ(sent->newTags[0], "fresh");
        EXPECT_FALSE(sent->context.empty());

        _store->Hold(false);
        _store->Deliver();
        Settle();
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_TRUE(View().pending.empty());
        EXPECT_EQ(View().windowTitle, "Todo");
        EXPECT_FALSE(Contains(FileText(), "fix-the-thing"));
        EXPECT_EQ(Posts(), 1U);
    }

    TEST_F(TodoPanelModelTest, AnOfflineStoreKeepsTheEntryWaitingAndTheRetryWaitsForItsDelay) {
        Open();
        _store->SetOffline(true);
        Fill("Later");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        EXPECT_EQ(Posts(), 1U);
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].state, TodoOutboxState::Waiting);

        Wait(kTodoRetrySeconds - 5.0);
        EXPECT_EQ(Posts(), 1U) << "no second try before the delay";

        Wait(10.0);
        EXPECT_EQ(Posts(), 2U);

        _store->SetOffline(false);
        Wait(kTodoRetrySeconds + 2.0);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, A200ThatIsNoEntryKeepsEveryWaitingEntryInTheListAndTheFile) {
        Open();
        _store->SetPostAnswer(200, "<html>maintenance</html>");
        File(*_model, "First kept");
        File(*_model, "Second kept");
        Wait(kTodoRetrySeconds * 3);

        ASSERT_EQ(_model->GetOutbox().Items().size(), 2U);
        for (const TodoOutboxItem& item : _model->GetOutbox().Items()) {
            EXPECT_EQ(item.state, TodoOutboxState::Waiting) << item.entry.id;
        }
        EXPECT_TRUE(Contains(FileText(), "first-kept")) << FileText();
        EXPECT_TRUE(Contains(FileText(), "second-kept")) << FileText();
        EXPECT_GT(Posts(), 1U) << "it is tried again after the delay";
        EXPECT_LE(Posts(), 4U) << "and not before it";

        _store->EchoPosts();
        Wait(kTodoRetrySeconds + 2.0);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, ARateLimitedEntryWaitsForTheDelayAndIsNotRefused) {
        Open();
        _store->SetPostAnswer(429, "");
        Fill("Slow down");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_EQ(Posts(), 1U);
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].state, TodoOutboxState::Waiting);

        _store->EchoPosts();
        Wait(kTodoRetrySeconds - 5.0);
        EXPECT_EQ(Posts(), 1U);
        Wait(10.0);
        EXPECT_EQ(Posts(), 2U);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, ARejectedSignInKeepsEveryEntryWaitingAndAnotherCliLoginSendsThem) {
        Open();
        _store->SetPostAnswer(401, R"({"detail": "Not authenticated"})");
        File(*_model, "Waits one");
        File(*_model, "Waits two");
        Wait(kTodoRetrySeconds * 3);

        EXPECT_EQ(Posts(), 1U) << "nothing more is sent with a rejected token";
        ASSERT_EQ(View().pending.size(), 2U);
        for (const TodoPendingRow& row : View().pending) {
            EXPECT_EQ(row.status, "Waiting") << row.id;
        }
        EXPECT_TRUE(View().showSignIn);
        EXPECT_TRUE(View().canSignIn);
        EXPECT_TRUE(Contains(View().stateText, "sign-in")) << View().stateText;

        _folder.Write("cli/login.json", Format(R"({{"url": "{}", "token": "a-new-token", "name": "Person"}})", kAddress));
        _store->EchoPosts();
        ASSERT_TRUE(Run(EditorCommandIds::kTodoSignIn));
        Settle();

        EXPECT_FALSE(View().showSignIn);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_EQ(Posts(), 3U);
        EXPECT_EQ(_store->CountPath("/api/v1/login/"), 0U);
    }

    TEST_F(TodoPanelModelTest, ARejectedSignInWithNoOtherLoginRunsTheBrowserFlowOfItsStore) {
        WriteCliLogin(kAddress);
        Open();
        _store->SetPostAnswer(401, "");
        Fill("Waits for the code");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_TRUE(View().showSignIn);
        View().loginAddress.clear();
        Settle();

        ASSERT_TRUE(Run(EditorCommandIds::kTodoSignIn));
        Settle();
        ASSERT_TRUE(View().signInRunning) << "the CLI holds the rejected token, so it is no way in: " << View().notice;
        EXPECT_EQ(_store->GetSeen().back().path, kTodoLoginStartPath);
        EXPECT_EQ(_store->GetSeen().back().address, kAddress);

        _store->EchoPosts();
        _store->PushLoginPoll(200, TodoFakeTransport::AllowedBody());
        Wait(10.0);
        EXPECT_FALSE(View().showSignIn) << View().signInText;
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, ARejectedSignInWithAnEmptyFieldTakesNoCliLoginOfAnotherStore) {
        Open();
        _store->SetPostAnswer(401, "");
        Fill("Waits for its store");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_TRUE(View().showSignIn);
        ASSERT_TRUE(View().loginAddress.empty());
        _folder.Write("cli/login.json", R"({"url": "https://other.example.org", "token": "a-new-token", "name": "Person"})");

        ASSERT_TRUE(Run(EditorCommandIds::kTodoSignIn));
        Settle();

        ASSERT_TRUE(View().signInRunning) << View().notice;
        EXPECT_EQ(_store->GetSeen().back().address, kAddress);
    }

    TEST_F(TodoPanelModelTest, SignedOutAWaitingEntrySaysItWaitsForASignIn) {
        TodoNewEntry entry;
        entry.id = "filed-before";
        entry.area = "engine";
        entry.title = "Filed before";
        TodoOutbox outbox;
        ASSERT_TRUE(outbox.Add(entry).has_value());
        ASSERT_TRUE(WriteTodoOutbox(User(), outbox).has_value());

        OpenSignedOut();

        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_EQ(View().pending[0].text, "Waiting for a sign-in");
    }

    TEST_F(TodoPanelModelTest, EntriesOfOneStoreAreNotPostedToAnotherUntilSendNow) {
        Open();
        _store->SetOffline(true);
        File(*_model, "For the first store");
        Settle();
        _store->SetOffline(false);
        const size_t before = Posts();

        TodoLogin login;
        login.url = "https://other.example.org";
        login.token = TodoSecret(String(kTodoTestToken));
        ASSERT_TRUE(WriteTodoLogin(User(), login).has_value());
        _model->OnOpenChanged(false);
        _model->OnOpenChanged(true);
        Wait(kTodoRetrySeconds * 3);

        EXPECT_EQ(Posts(), before) << "nothing of the first store goes to the second by itself";
        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_TRUE(Contains(View().pending[0].text, "filed for https://todo.example.org")) << View().pending[0].text;
        EXPECT_EQ(View().pending[0].style, PanelTextStyle::Warning);
        EXPECT_TRUE(View().pending[0].canSendNow);

        ASSERT_TRUE(Run(EditorCommandIds::kTodoSendNow, "for-the-first-store"));
        Settle();
        EXPECT_EQ(Posts(), before + 1);
        EXPECT_EQ(LastPost().address, "https://other.example.org");
        EXPECT_FALSE(Contains(LastPost().body, "\"store\"")) << LastPost().body;
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, AnEntryOfNoStoreWaitsForSendNow) {
        TodoNewEntry entry;
        entry.id = "from-an-older-editor";
        entry.area = "engine";
        entry.title = "From an older editor";
        TodoOutbox outbox;
        ASSERT_TRUE(outbox.Add(entry).has_value());
        ASSERT_TRUE(WriteTodoOutbox(User(), outbox).has_value());

        Open();
        Wait(kTodoRetrySeconds);

        EXPECT_EQ(Posts(), 0U);
        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_TRUE(Contains(View().pending[0].text, "filed for no store")) << View().pending[0].text;

        Run(EditorCommandIds::kTodoSendNow, "from-an-older-editor");
        Settle();
        EXPECT_EQ(Posts(), 1U);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, ATakenIdOfAFreshEntryIsReplacedByTheNextOne) {
        Open();
        _store->PushPostAnswer(409, String(kRefusal));
        Fill("Seen before");
        Run(EditorCommandIds::kTodoSend);
        Settle();

        EXPECT_EQ(Posts(), 2U);
        EXPECT_TRUE(Contains(LastPost().body, "\"seen-before-2\"")) << LastPost().body;
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, AStoreThatTakesNoIdRefusesTheEntryAfterAFewRenames) {
        Open();
        _store->SetPostAnswer(409, String(kRefusal));
        Fill("Never free");
        Run(EditorCommandIds::kTodoSend);
        Wait(kTodoRetrySeconds * 3);

        EXPECT_EQ(Posts(), 1U + kTodoMaxIdRenames);
        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_EQ(View().pending[0].status, "Refused");
        EXPECT_TRUE(Contains(View().pending[0].text, "The id is used")) << View().pending[0].text;
    }

    TEST_F(TodoPanelModelTest, ATakenIdAfterAnUnansweredTryIsNeverPostedAsASecondCopy) {
        Open();
        _store->SetOffline(true);
        Fill("Perhaps there");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_EQ(Posts(), 1U);
        // Another editor run: only the file knows of the try
        _model.Reset();
        TodoSession::GetInstance().ReloadSignIn();
        _store->SetOffline(false);
        _store->SetPostAnswer(409, String(kRefusal));
        _model = MakeModel();
        _model->OnOpenChanged(true);
        Wait(kTodoRetrySeconds * 2);

        EXPECT_EQ(Posts(), 2U);
        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_EQ(View().pending[0].id, "perhaps-there");
        EXPECT_EQ(View().pending[0].status, "Refused");
        EXPECT_TRUE(Contains(View().pending[0].text, "sent before")) << View().pending[0].text;

        Run(EditorCommandIds::kTodoSendNow, "perhaps-there");
        Wait(kTodoRetrySeconds * 2);
        EXPECT_EQ(Posts(), 3U) << "asked again by the person, and still no copy under another id";
        EXPECT_EQ(View().pending[0].status, "Refused");
    }

    TEST_F(TodoPanelModelTest, AnAnswerThatTheStoreTookNothingForgetsTheTry) {
        Open();
        _store->PushPostAnswer(429, "");
        _store->PushPostAnswer(409, String(kRefusal));
        Fill("Only slowed");
        Run(EditorCommandIds::kTodoSend);
        Wait(kTodoRetrySeconds + 5.0);

        EXPECT_EQ(Posts(), 3U);
        EXPECT_TRUE(Contains(LastPost().body, "\"only-slowed-2\"")) << LastPost().body;
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, TwoTitlesWithNoAsciiLetterGetDifferentIds) {
        Open();
        _store->Hold(true);
        File(*_model, "Первая");
        File(*_model, "Вторая");

        ASSERT_EQ(_model->GetOutbox().Items().size(), 2U);
        const String& first = _model->GetOutbox().Items()[0].entry.id;
        const String& second = _model->GetOutbox().Items()[1].entry.id;
        EXPECT_NE(first, second);
        // `entry-<yyyymmdd>-<4 hex>`, or with `-2` should the two draws meet
        EXPECT_TRUE(StringView(first).starts_with("entry-20")) << first;
        EXPECT_EQ(first.size(), StringView("entry-20260102-1a2b").size()) << first;
    }

    TEST_F(TodoPanelModelTest, SendNowSkipsTheDelay) {
        Open();
        _store->SetOffline(true);
        Fill("Now");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_EQ(Posts(), 1U);

        _store->SetOffline(false);
        Run(EditorCommandIds::kTodoSendNow, "now");
        Settle();
        EXPECT_EQ(Posts(), 2U);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, ARefusedEntryKeepsItsTextIsNeverRetriedAndEditBringsItBack) {
        Open();
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("Same title");
        Run(EditorCommandIds::kTodoSend);
        Settle();

        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_EQ(View().pending[0].status, "Refused");
        EXPECT_EQ(View().pending[0].style, PanelTextStyle::Error);
        EXPECT_TRUE(View().pending[0].canEdit);
        EXPECT_FALSE(View().pending[0].text.empty());
        EXPECT_TRUE(Contains(FileText(), "Same title")) << "the text stays on disk";
        Wait(kTodoRetrySeconds * 3);
        EXPECT_EQ(Posts(), 1U);

        ASSERT_TRUE(Run(EditorCommandIds::kTodoEdit, "same-title"));
        Settle();
        EXPECT_EQ(View().title, "Same title");
        EXPECT_EQ(View().body, "What is wrong");
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U) << "the entry stays until the edited one is queued";
        EXPECT_TRUE(Contains(FileText(), "Same title"));
        EXPECT_FALSE(View().pending[0].canEdit);
        EXPECT_FALSE(View().pending[0].canSendNow);
        EXPECT_TRUE(View().pending[0].canDiscard);
        Run(EditorCommandIds::kTodoSendNow, "same-title");
        Wait(kTodoRetrySeconds);
        EXPECT_EQ(Posts(), 1U);

        _store->EchoPosts();
        _store->Hold(true);
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].entry.id, "same-title-2") << "the id the store may hold is not used again";
        EXPECT_FALSE(View().canKeepContext);
    }

    TEST_F(TodoPanelModelTest, AnEditedEntryTakesTheContextOfItsFirstFilingUnlessToldNot) {
        Open();
        _host.selection.scene = "Main";
        SceneSelectedNode node;
        node.path = "Root/Seen";
        _host.selection.nodes.push_back(node);
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("Kept");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        _host.selection.nodes[0].path = "Root/Later";
        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        Settle();
        EXPECT_FALSE(View().canKeepContext);

        Run(EditorCommandIds::kTodoEdit, "kept");
        Settle();
        EXPECT_TRUE(View().canKeepContext);
        EXPECT_TRUE(Contains(View().contextPreview, "Root/Seen")) << View().contextPreview;
        View().keepContext = false;
        Settle();
        EXPECT_TRUE(Contains(View().contextPreview, "Root/Later")) << View().contextPreview;
        View().keepContext = true;
        Settle();
        EXPECT_TRUE(Contains(View().contextPreview, "Root/Seen"));

        _store->EchoPosts();
        Run(EditorCommandIds::kTodoSend);
        Settle();
        EXPECT_TRUE(Contains(LastPost().body, "Root/Seen")) << LastPost().body;
        EXPECT_FALSE(Contains(LastPost().body, "Root/Later"));
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_TRUE(Contains(View().contextPreview, "Root/Later")) << "the next entry gathers its own";
    }

    TEST_F(TodoPanelModelTest, AModelMadeAgainBetweenEditAndSendStillHasTheRefusedEntry) {
        Open();
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("Survivor");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        Run(EditorCommandIds::kTodoEdit, "survivor");
        Settle();

        _model = MakeModel();
        _model->OnOpenChanged(true);
        Settle();

        ASSERT_EQ(View().pending.size(), 1U);
        EXPECT_EQ(View().pending[0].status, "Refused");
        EXPECT_TRUE(View().pending[0].canEdit);
    }

    TEST_F(TodoPanelModelTest, ClearAndDiscardEndTheEditAndTheFormSendsAsNew) {
        Open();
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("Old");
        Run(EditorCommandIds::kTodoSend);
        Settle();

        Run(EditorCommandIds::kTodoEdit, "old");
        Run(EditorCommandIds::kTodoClearForm);
        Settle();
        EXPECT_TRUE(View().pending[0].canEdit);
        EXPECT_FALSE(View().canKeepContext);

        Run(EditorCommandIds::kTodoEdit, "old");
        Run(EditorCommandIds::kTodoDiscard, "old");
        Settle();
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_FALSE(View().canKeepContext);
        EXPECT_EQ(View().title, "Old");
        _store->EchoPosts();
        Run(EditorCommandIds::kTodoSend);
        Settle();
        EXPECT_TRUE(View().formError.empty()) << View().formError;
        EXPECT_TRUE(Contains(LastPost().body, "old-2")) << LastPost().body;
    }

    TEST_F(TodoPanelModelTest, AnEditedEntryAnotherEditorSendsAgainIsNotReplaced) {
        Open();
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("Shared");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        Run(EditorCommandIds::kTodoEdit, "shared");
        ASSERT_TRUE(ChangeTodoOutbox(User(), [](TodoOutbox& outbox) -> std::expected<void, String> {
                        outbox.Retry("shared");
                        return {};
                    }).has_value());

        Run(EditorCommandIds::kTodoSend);

        EXPECT_FALSE(View().formError.empty());
        EXPECT_EQ(View().title, "Shared");
        EXPECT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].entry.id, "shared");
    }

    TEST_F(TodoPanelModelTest, EditKeepsAFormThatHoldsTextAndDiscardRemovesAnEntry) {
        Open();
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("First");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        Fill("Second");
        Run(EditorCommandIds::kTodoEdit, "first");
        EXPECT_EQ(View().title, "Second");
        EXPECT_FALSE(View().formError.empty());
        EXPECT_EQ(_model->GetOutbox().Items().size(), 1U);

        Run(EditorCommandIds::kTodoDiscard, "first");
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        Run(EditorCommandIds::kTodoClearForm);
        EXPECT_TRUE(View().title.empty());
    }

    TEST_F(TodoPanelModelTest, TheFormIsCheckedBeforeAnythingIsQueued) {
        Open();
        Run(EditorCommandIds::kTodoSend);
        EXPECT_FALSE(View().formError.empty());
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_EQ(Posts(), 0U);
        _model->Update();
        EXPECT_FALSE(View().formError.empty()) << "the asset shows formError itself, so a frame keeps it";

        View().title = "Typed";
        _model->Update();
        EXPECT_TRUE(View().formError.empty()) << "an edit takes the sentence away";
    }

    TEST_F(TodoPanelModelTest, TheDefaultAreaIsChosenOnceAndAChoiceStays) {
        Open();
        ASSERT_EQ(View().areaItems.size(), 3U);
        EXPECT_EQ(View().areaItems[2], "owner") << "a stopped area is last";
        EXPECT_EQ(View().areaHints[2], "stopped");
        EXPECT_TRUE(View().areaHints[0].empty());
        EXPECT_TRUE(View().hasAreas);
        EXPECT_EQ(View().area, "engine");

        View().area = "chess";
        Settle();
        Run(EditorCommandIds::kTodoRefresh);
        _store->SetAreas(R"([{"id": "chess", "title": "Chess"}, {"id": "engine", "title": "Engine"}, {"id": "web", "title": "Web"}])");
        Run(EditorCommandIds::kTodoRefresh);
        Settle();
        EXPECT_EQ(View().area, "chess") << "the person's choice stays over a refresh";

        _store->SetAreas(R"([{"id": "engine", "title": "Engine"}])");
        Run(EditorCommandIds::kTodoRefresh);
        Settle();
        EXPECT_EQ(View().area, "engine") << "an area the store no longer has is dropped";
    }

    TEST_F(TodoPanelModelTest, TheTagHintNamesTheTagsTheStoreHasNot) {
        Open();
        View().tagsText = "UI, fresh, Other";
        _model->Update();
        EXPECT_EQ(View().tagHint, "new tag: fresh, other");
        EXPECT_FALSE(View().tagHint.empty());
        View().tagsText = "ui";
        _model->Update();
        EXPECT_TRUE(View().tagHint.empty());
        EXPECT_TRUE(View().tagHint.empty());
    }

    TEST_F(TodoPanelModelTest, ThePreviewMovesWithItsKeysAndOnlyWithThem) {
        Open();
        EXPECT_FALSE(Contains(View().contextPreview, "node:"));
        const size_t reads = _host.selectionReads;

        SceneSelectedNode node;
        node.path = "Root/Ball";
        _host.selection.scene = "Main";
        _host.selection.nodes.push_back(node);
        Settle();
        EXPECT_EQ(_host.selectionReads, reads) << "the selection is read when an event says it moved";
        EXPECT_FALSE(Contains(View().contextPreview, "node:"));

        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        Settle();
        EXPECT_EQ(_host.selectionReads, reads + 1);
        EXPECT_TRUE(Contains(View().contextPreview, "node: Root/Ball"));
        EXPECT_TRUE(Contains(View().contextPreview, "scene: Main"));

        AssetSelectedEvent::Emit("config/Thing.xml"_intern);
        Settle();
        EXPECT_TRUE(Contains(View().contextPreview, "asset: config/Thing.xml"));
        EXPECT_EQ(_host.selectionReads, reads + 2) << "a rebuild reads the selection once, and a settled frame never";

        EXPECT_FALSE(Contains(View().contextPreview, "screenshot:"));
        SaveViewportCapture(Image());
        Settle();
        EXPECT_TRUE(Contains(View().contextPreview, "screenshot:"));

        _history.Add(LogLevel::Warning, "Something odd happened", LogSite{}, "12:00:00.000");
        Settle();
        EXPECT_FALSE(Contains(View().contextPreview, "Something odd happened")) << "the log alone waits for its turn";
        Wait(kTodoLogPreviewSeconds);
        EXPECT_TRUE(Contains(View().contextPreview, "Something odd happened"));

        View().attachContext = false;
        Settle();
        EXPECT_EQ(View().contextPreview, "Context is not attached");
        SceneNodeSelectedEvent::Emit(nullptr, nullptr);
        Settle();
        // +2 above, one rebuild for the capture and one for the log line; none for the switched-off context and the event after it
        EXPECT_EQ(_host.selectionReads, reads + 4) << "a context that is not attached reads nothing";
    }

    TEST_F(TodoPanelModelTest, DebugLinesAndAHiddenTabReadNothing) {
        Open();
        const size_t reads = _host.selectionReads;

        _history.Add(LogLevel::Debug, "noise", LogSite{}, "12:00:00.000");
        Wait(kTodoLogPreviewSeconds * 3);
        EXPECT_EQ(_host.selectionReads, reads);

        View().newEntryShown = false;
        _history.Add(LogLevel::Info, "Loaded", LogSite{}, "12:00:00.000");
        _history.Add(LogLevel::Debug, "more noise", LogSite{}, "12:00:00.000");
        Wait(kTodoLogPreviewSeconds * 3);
        EXPECT_EQ(_host.selectionReads, reads);

        View().newEntryShown = true;
        Settle();
        EXPECT_EQ(_host.selectionReads, reads + 1);
        EXPECT_TRUE(Contains(View().contextPreview, "Loaded"));

        _history.Add(LogLevel::Info, "Again", LogSite{}, "12:00:00.000");
        Settle();
        EXPECT_EQ(_host.selectionReads, reads + 1) << "not twice within the limit";
    }

    TEST_F(TodoPanelModelTest, TheContextIsSentOnlyWhenAttached) {
        Open();
        _store->Hold(true);
        Fill("With");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        EXPECT_FALSE(ParseTodoNewEntry(LastPost().body)->context.empty());

        _store->Hold(false);
        _store->Deliver();
        Settle();
        Fill("Without");
        View().attachContext = false;
        Run(EditorCommandIds::kTodoSend);
        Settle();
        EXPECT_TRUE(ParseTodoNewEntry(LastPost().body)->context.empty());
    }

    TEST_F(TodoPanelModelTest, ASettledFrameAllocatesNothing) {
        Open();
        Fill("Waiting one");
        _store->SetOffline(true);
        Run(EditorCommandIds::kTodoSend);
        Settle();
        View().tagsText = "ui, fresh";
        Settle();
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSettleFrames; ++i) {
                _model->Update();
            }
        });
    }

    TEST_F(TodoPanelModelTest, AClosedPanelRunsNoCommandAndSendsNothing) {
        Open();
        Fill("Typed while open");
        _model->OnOpenChanged(false);
        EXPECT_TRUE(Run(EditorCommandIds::kTodoSend)) << "the command is the model's, so it is answered";
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_FALSE(View().title.empty());

        _model->OnOpenChanged(true);
        Run(EditorCommandIds::kTodoSend);
        _model->OnOpenChanged(false);
        const size_t posts = Posts();
        Wait(kTodoRetrySeconds * 2);
        EXPECT_EQ(Posts(), posts) << "a closed tab sends nothing";
        EXPECT_FALSE(Run("some.other"_intern));
    }

    TEST_F(TodoPanelModelTest, ANewEntryRequestNeverOpensThePanelButAsksForItsTabAndSeedsTheBodyWhetherThePanelWasOpenOrNot) {
        FakeEditorPanel panel;
        panel.isOpen = true;
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTodo, panel);
        Open();
        TodoNewEntryRequestEvent::Emit("claude-1", "Claude");
        Settle();
        EXPECT_TRUE(panel.isOpen) << "the panel was open and stays so";
        EXPECT_TRUE(View().selectNewEntryTab);
        EXPECT_EQ(View().body, "From the chat \"claude-1\" (Claude).");

        _model->OnOpenChanged(false);
        panel.isOpen = false;
        View().body.clear();
        TodoNewEntryRequestEvent::Emit("Shell 2", "Shell");
        EXPECT_FALSE(panel.isOpen) << "a chat never opens the Todo panel";
        _model->OnOpenChanged(true);
        Settle();
        EXPECT_TRUE(View().selectNewEntryTab) << "the tab is selected when the person opens the panel";
        EXPECT_EQ(View().body, "From the chat \"Shell 2\" (Shell).");
    }

    TEST_F(TodoPanelModelTest, ANewEntryRequestNeverReplacesWhatThePersonTyped) {
        FakeEditorPanel panel;
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTodo, panel);
        Open();
        View().title = "My title";
        View().body = "Typed text";
        View().attachContext = false;
        Settle();
        TodoNewEntryRequestEvent::Emit("claude-1", "Claude");
        Settle();
        EXPECT_EQ(View().body, "Typed text\n\nFrom the chat \"claude-1\" (Claude).");
        EXPECT_EQ(View().title, "My title");
        EXPECT_FALSE(View().attachContext);
    }

    TEST_F(TodoPanelModelTest, AClosingPanelTakesTheRequestToSelectTheTabBack) {
        FakeEditorPanel panel;
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTodo, panel);
        Open();
        TodoNewEntryRequestEvent::Emit("claude-1", "Claude");
        ASSERT_TRUE(View().selectNewEntryTab);
        _model->OnOpenChanged(false);
        EXPECT_FALSE(View().selectNewEntryTab) << "a tab that is not drawn clears nothing";
    }

    TEST_F(TodoPanelModelTest, ANewEntryRequestWithNoTodoPanelRegisteredChangesNothing) {
        Open();
        TodoNewEntryRequestEvent::Emit("claude-1", "Claude");
        Settle();
        EXPECT_TRUE(View().body.empty());
        EXPECT_FALSE(View().selectNewEntryTab);
    }

    TEST_F(TodoPanelModelTest, ARestartedEditorFindsTheQueuedEntriesInTheFile) {
        Open();
        _store->SetOffline(true);
        Fill("Kept for later");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        _model.Reset();

        _model = MakeModel();
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].entry.title, "Kept for later");
        EXPECT_EQ(_model->GetOutbox().Items()[0].state, TodoOutboxState::Waiting);
    }

    TEST_F(TodoPanelModelTest, TwoEditorsOverOneFolderKeepEachOthersEntries) {
        Open();
        _store->Hold(true);
        const IntrusivePtr<TodoPanelModel> other = OpenOther();
        File(*_model, "From the first");
        File(*other, "From the second");
        EXPECT_TRUE(Contains(FileText(), "from-the-first")) << FileText();
        EXPECT_TRUE(Contains(FileText(), "from-the-second")) << FileText();
        EXPECT_EQ(other->GetOutbox().Items().size(), 2U) << "the list shows what the file holds";
    }

    TEST_F(TodoPanelModelTest, AnEntryDiscardedInOneEditorIsNotWrittenBackByTheOther) {
        Open();
        // A request that stays on its way, so neither editor sends what the other filed
        _store->Hold(true);
        File(*_model, "Thrown away");
        const IntrusivePtr<TodoPanelModel> other = OpenOther();
        _model->RunCommand(PoolString(EditorCommandIds::kTodoDiscard).ToStringView(), "thrown-away");
        File(*other, "Kept");
        EXPECT_FALSE(Contains(FileText(), "thrown-away")) << FileText();
        EXPECT_TRUE(Contains(FileText(), "kept")) << FileText();
    }

    TEST_F(TodoPanelModelTest, AnEntryDiscardedWhileTheFileCouldNotBeWrittenDoesNotComeBack) {
        Open();
        _store->SetOffline(true);
        File(*_model, "Thrown away");
        Settle();
        {
            const auto held = EditorFileLock::Acquire(User() / kTodoOutboxLockFile, 0);
            ASSERT_TRUE(held.has_value()) << held.error();
            ASSERT_TRUE(Run(EditorCommandIds::kTodoDiscard, "thrown-away"));
            Settle();
            EXPECT_FALSE(View().notice.empty());
            EXPECT_TRUE(View().pending.empty());
            ASSERT_TRUE(Contains(FileText(), "thrown-away")) << "the write failed";
        }

        File(*_model, "Kept");

        EXPECT_FALSE(Contains(FileText(), "thrown-away")) << FileText();
        EXPECT_TRUE(Contains(FileText(), "kept")) << FileText();
    }

    TEST_F(TodoPanelModelTest, NothingIsSentWhileAnotherEditorIsSending) {
        Open();
        Optional<EditorFileLock> other = TakeSendLock();
        ASSERT_TRUE(other.has_value());
        Fill("Held back");
        Run(EditorCommandIds::kTodoSend);
        Wait(kTodoSendLockRetrySeconds * 3);
        EXPECT_EQ(Posts(), 0U);
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].state, TodoOutboxState::Waiting);

        other.reset();
        Wait(kTodoSendLockRetrySeconds + kStep);
        EXPECT_EQ(Posts(), 1U);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, SendNowDoesNotWaitAfterAnotherEditorWasSending) {
        Open();
        Optional<EditorFileLock> other = TakeSendLock();
        ASSERT_TRUE(other.has_value());
        Fill("Asked for");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        other.reset();
        Settle();
        ASSERT_EQ(Posts(), 0U) << "the next try waits, with the clock standing";

        Run(EditorCommandIds::kTodoSendNow, "asked-for");
        Settle();
        EXPECT_EQ(Posts(), 1U);
    }

    TEST_F(TodoPanelModelTest, AnEntryAnotherEditorDiscardedIsNeverPosted) {
        Open();
        Optional<EditorFileLock> other = TakeSendLock();
        ASSERT_TRUE(other.has_value());
        Fill("Gone elsewhere");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_TRUE(ChangeTodoOutbox(User(), [](TodoOutbox& outbox) -> std::expected<void, String> {
                        outbox.Discard("gone-elsewhere");
                        return {};
                    }).has_value());

        other.reset();
        Wait(kTodoSendLockRetrySeconds * 3);
        EXPECT_EQ(Posts(), 0U);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, AnEntryOneEditorSentIsNotPostedByTheOther) {
        Open();
        File(*_model, "Sent once");
        // The second editor reads the file and sends before this one has a frame
        const IntrusivePtr<TodoPanelModel> other = OpenOther();
        ASSERT_EQ(Posts(), 1U);
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U) << "this list is from before";
        Settle();
        EXPECT_EQ(Posts(), 1U);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, APanelClosedWithARequestOnItsWayTakesTheAnswerAndLetsTheSendLockGo) {
        Open();
        _store->Hold(true);
        Fill("Closing");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        ASSERT_EQ(Posts(), 1U);
        EXPECT_FALSE(TakeSendLock().has_value()) << "held while the request is on its way";

        _model->OnOpenChanged(false);
        _store->Hold(false);
        _store->Deliver();
        const size_t asked = _store->GetSeen().size();
        RenderEvents::ImGuiNewFrameEvent::Emit();
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_FALSE(Contains(FileText(), "closing"));
        EXPECT_TRUE(TakeSendLock().has_value());
        EXPECT_EQ(_store->GetSeen().size(), asked) << "a closed panel asks the store nothing";
    }

    TEST_F(TodoPanelModelTest, AnOutboxFileThatCannotBeUsedIsNeverOverwritten) {
#ifdef _WIN32
        GTEST_SKIP() << "Windows has no file mode to ask";
#else
        WriteSignIn();
        ASSERT_TRUE(WriteTodoOutbox(User(), TodoOutbox()).has_value());
        ASSERT_EQ(::chmod(String(OutboxFile().View()).c_str(), 0644), 0);
        const String before = FileText();
        _model = MakeModel();
        _model->OnOpenChanged(true);
        Settle();
        EXPECT_FALSE(View().notice.empty());
        EXPECT_FALSE(View().canSend);
        Fill("Cannot");
        Run(EditorCommandIds::kTodoSend);
        EXPECT_FALSE(View().formError.empty());
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_EQ(FileText(), before);
#endif
    }

    TEST_F(TodoPanelModelTest, TheTokenIsNeverInTheViewOrTheOutboxFile) {
        Open();
        _store->SetOffline(true);
        Fill("Secret kept");
        Run(EditorCommandIds::kTodoSend);
        Wait(kTodoRetrySeconds + 2.0);
        _store->SetPostAnswer(422, String(kRefusal));
        _store->SetOffline(false);
        Wait(kTodoRetrySeconds + 2.0);
        Run(EditorCommandIds::kTodoSignIn);

        const TodoPanelView& view = _model->GetView();
        EXPECT_FALSE(Contains(FileText(), kTodoTestToken));
        for (const String* text : {&view.stateText, &view.notice, &view.formError, &view.contextPreview, &view.windowTitle, &view.tagHint}) {
            EXPECT_FALSE(Contains(*text, kTodoTestToken)) << *text;
        }
        for (const TodoPendingRow& row : view.pending) {
            EXPECT_FALSE(Contains(row.text, kTodoTestToken));
        }
        _store->ExpectTokenOnlyWhereItBelongs();
    }

    TEST_F(TodoPanelModelTest, ACliLoginAndAnEmptyFieldSignInWithNoRequestToTheStoreForTheSignIn) {
        WriteCliLogin(kAddress);
        OpenSignedOut();
        View().loginAddress.clear();
        Settle();
        EXPECT_TRUE(View().showSignIn);
        EXPECT_TRUE(View().canSignIn);

        Run(EditorCommandIds::kTodoSignIn);
        Settle();

        EXPECT_FALSE(View().showSignIn);
        EXPECT_TRUE(View().notice.empty()) << View().notice.c_str();
        EXPECT_FALSE(View().signInRunning);
        for (const TodoFakeTransport::Seen& seen : _store->GetSeen()) {
            EXPECT_NE(seen.path, kTodoLoginStartPath);
        }
        const auto stored = ReadTodoLogin(User());
        ASSERT_TRUE(stored.has_value());
        ASSERT_TRUE(stored->has_value());
        EXPECT_EQ((*stored)->url, kAddress);
        ExpectNoSecretInTheView();
    }

    TEST_F(TodoPanelModelTest, ACliLoginIsTakenWhenTheFieldNamesItsStore) {
        WriteCliLogin(kAddress);
        OpenSignedOut();
        EXPECT_EQ(View().loginAddress, kAddress) << "filled from the CLI's login";

        View().loginAddress = "https://TODO.example.org/";
        Settle();
        Run(EditorCommandIds::kTodoSignIn);
        Settle();

        EXPECT_FALSE(View().showSignIn);
        EXPECT_FALSE(View().signInRunning);
    }

    TEST_F(TodoPanelModelTest, AnotherTypedAddressStartsTheBrowserFlowEvenWithACliLogin) {
        WriteCliLogin(kAddress);
        OpenSignedOut();

        ASSERT_NO_FATAL_FAILURE(PressSignIn("https://other.example.org"));

        EXPECT_TRUE(View().showSignIn);
        EXPECT_TRUE(View().signInRunning);
        ASSERT_EQ(_store->GetSeen().size(), 1U);
        EXPECT_EQ(_store->GetSeen()[0].path, kTodoLoginStartPath);
        EXPECT_EQ(_store->GetSeen()[0].address, "https://other.example.org");
        EXPECT_FALSE(ReadTodoLogin(User()).value().has_value());
    }

    TEST_F(TodoPanelModelTest, NoCliLoginAndNoAddressSaysWhatToDoAndAsksNothing) {
        OpenSignedOut();
        EXPECT_TRUE(View().loginAddress.empty());
        EXPECT_TRUE(View().canSignIn);

        Run(EditorCommandIds::kTodoSignIn);
        Settle();

        EXPECT_FALSE(View().notice.empty());
        EXPECT_TRUE(Contains(View().notice, "Advanced")) << View().notice;
        EXPECT_TRUE(View().showSignIn);
        EXPECT_FALSE(View().signInRunning);
        EXPECT_TRUE(_store->GetSeen().empty());
    }

    TEST_F(TodoPanelModelTest, AnUnusableCliFileIsToldWithNoAddressAndLeftForTheBrowserFlowWithOne) {
        _folder.Write("cli/login.json", "{");
        OpenSignedOut();
        Run(EditorCommandIds::kTodoSignIn);
        Settle();
        EXPECT_FALSE(View().notice.empty());
        EXPECT_TRUE(Contains(View().notice, "todo.py")) << View().notice;
        EXPECT_FALSE(Contains(View().notice, "Advanced")) << "that file's own sentence, not the advice for no file";
        EXPECT_TRUE(_store->GetSeen().empty());

        ASSERT_NO_FATAL_FAILURE(PressSignIn());
        EXPECT_TRUE(View().signInRunning);
        EXPECT_TRUE(View().notice.empty()) << View().notice.c_str();
    }

    TEST_F(TodoPanelModelTest, TheAddressFieldIsFilledForThePersonAndNeverOverWhatIsTyped) {
        WriteCliLogin(kAddress);
        OpenSignedOut();
        EXPECT_EQ(View().loginAddress, kAddress);

        View().loginAddress = "https://typed.example.org";
        Settle();
        _model->OnOpenChanged(false);
        _model->OnOpenChanged(true);
        Settle();
        EXPECT_EQ(View().loginAddress, "https://typed.example.org");
    }

    TEST_F(TodoPanelModelTest, WhenTheSignInGoesAwayTheFieldGetsTheLastStoreOfTheRun) {
        Open();
        EXPECT_TRUE(View().loginAddress.empty()) << "signed in: nothing to fill";
        RemoveFileIfPresent(User() / kTodoLoginFile);
        TodoSession::GetInstance().ReloadSignIn();
        Settle();

        EXPECT_TRUE(View().showSignIn);
        EXPECT_EQ(View().loginAddress, kAddress);
    }

    TEST_F(TodoPanelModelTest, WhenTheSignInGoesAwayTheCliLoginsStoreWinsOverTheLastOne) {
        Open();
        WriteCliLogin("https://cli.example.org");
        RemoveFileIfPresent(User() / kTodoLoginFile);
        TodoSession::GetInstance().ReloadSignIn();
        Settle();

        EXPECT_EQ(View().loginAddress, "https://cli.example.org");
    }

    TEST_F(TodoPanelModelTest, TheWindowTitleCountsTheWaitingEntries) {
        Open();
        _store->SetOffline(true);
        Fill("One");
        Run(EditorCommandIds::kTodoSend);
        Fill("Two");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        EXPECT_EQ(View().windowTitle, "Todo (2)");
    }

    TEST_F(TodoPanelModelTest, AnEntryCanBeFiledWhileTheStoreIsOfflineFromTheFirstOpen) {
        _store->SetOffline(true);
        Open();
        EXPECT_TRUE(View().canSend);
        Fill("Filed offline");
        Run(EditorCommandIds::kTodoSend);

        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].state, TodoOutboxState::Waiting);
        EXPECT_FALSE(_model->GetOutbox().Items()[0].entry.area.empty());

        _store->SetOffline(false);
        Wait(kTodoRetrySeconds + 2.0);
        EXPECT_TRUE(_model->GetOutbox().Items().empty());
    }

    TEST_F(TodoPanelModelTest, ReopeningTheTabWhileAnEntryIsBeingSentDoesNotSendItTwice) {
        Open();
        _store->Hold(true);
        Fill("Sent once");
        Run(EditorCommandIds::kTodoSend);
        Settle();

        _model->OnOpenChanged(false);
        _store->Hold(false);
        _store->Deliver();
        _model->OnOpenChanged(true);
        Settle();

        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_EQ(Posts(), 1U);
    }

    TEST_F(TodoPanelModelTest, ANewModelTakesTheAnswerOfARequestAnotherModelSent) {
        Open();
        _store->Hold(true);
        Fill("Sent by the first");
        Run(EditorCommandIds::kTodoSend);
        Settle();

        _model.Reset();
        _store->Hold(false);
        _store->Deliver();
        _model = MakeModel();
        _model->OnOpenChanged(true);
        Settle();

        EXPECT_TRUE(_model->GetOutbox().Items().empty());
        EXPECT_EQ(Posts(), 1U);
    }

    TEST_F(TodoPanelModelTest, TheStateLineNamesThePersonAndTheStore) {
        Open();
        EXPECT_TRUE(Contains(View().stateText, "Person")) << View().stateText;
        EXPECT_TRUE(Contains(View().stateText, "todo.example.org")) << View().stateText;
        EXPECT_FALSE(Contains(View().stateText, kTodoTestToken));
    }

    TEST_F(TodoPanelModelTest, EditKeepsAFormThatHoldsOnlyTags) {
        Open();
        _store->SetPostAnswer(422, String(kRefusal));
        Fill("Refused");
        Run(EditorCommandIds::kTodoSend);
        Settle();
        View().tagsText = "typed";
        Run(EditorCommandIds::kTodoEdit, "refused");
        EXPECT_EQ(View().tagsText, "typed");
        EXPECT_EQ(_model->GetOutbox().Items().size(), 1U);
    }

    TEST_F(TodoPanelModelTest, TheTitleIsQueuedTrimmed) {
        Open();
        _store->SetOffline(true);
        Fill("  Padded title \n");
        Run(EditorCommandIds::kTodoSend);
        ASSERT_EQ(_model->GetOutbox().Items().size(), 1U);
        EXPECT_EQ(_model->GetOutbox().Items()[0].entry.title, "Padded title");
    }

    TEST_F(TodoPanelModelTest, SignInRunsOnlyWhileThePanelIsOpen) {
        _model = MakeModel();
        View().loginAddress = String(kAddress);
        EXPECT_TRUE(Run(EditorCommandIds::kTodoSignIn)) << "a closed panel owns the command and does nothing";
        EXPECT_TRUE(_store->GetSeen().empty());

        _model->OnOpenChanged(true);
        Settle();
        EXPECT_TRUE(View().canSignIn);
        EXPECT_TRUE(View().showSignIn);
    }

    TEST_F(TodoPanelModelTest, ARefusedAddressIsANoticeThatDoesNotQuoteIt) {
        OpenSignedOut();

        ASSERT_NO_FATAL_FAILURE(PressSignIn("https://todo.example.org/secret-path"));

        EXPECT_FALSE(View().notice.empty());
        EXPECT_FALSE(Contains(View().notice, "secret-path")) << View().notice;
        EXPECT_TRUE(_store->GetSeen().empty());
        EXPECT_FALSE(View().signInRunning);
    }

    TEST_F(TodoPanelModelTest, TheCodeAndThePageAreShownAndThePageIsOpenedOnce) {
        OpenSignedOut();

        ASSERT_NO_FATAL_FAILURE(PressSignIn());

        ASSERT_EQ(_store->GetSeen().size(), 1U);
        EXPECT_EQ(_store->GetSeen()[0].path, kTodoLoginStartPath);
        EXPECT_TRUE(View().signInRunning);
        EXPECT_EQ(View().signInCode, kTodoTestCode);
        EXPECT_EQ(View().signInPage, kTodoTestPage);
        EXPECT_FALSE(View().signInPage.empty());
        EXPECT_FALSE(View().signInText.empty());
        EXPECT_EQ(View().signInStyle, PanelTextStyle::Normal);
        EXPECT_EQ(View().stateText, "Signing in...");
        EXPECT_FALSE(View().canSignIn);
        EXPECT_EQ(View().loginAddress, kAddress) << "the field keeps what the person typed";
        ASSERT_EQ(gOpened.size(), 1U) << "once, however many frames follow";
        EXPECT_EQ(gOpened[0], kTodoTestPage);
        ExpectNoSecretInTheView();
    }

    TEST_F(TodoPanelModelTest, APageOfAnotherOriginIsShownButNotOpenedAndAnUntrustedOneIsNotShownEither) {
        _store->SetLoginStart(200, Format(R"({{"url": "https://other.example.org/login", "code": "{}", "secret": "{}", "expiresIn": 600, "interval": 5}})", kTodoTestCode, kTodoTestSecret));
        OpenSignedOut();

        ASSERT_NO_FATAL_FAILURE(PressSignIn());

        EXPECT_TRUE(View().signInRunning);
        EXPECT_EQ(View().signInCode, kTodoTestCode) << "the person can open the store's own page and type it";
        EXPECT_EQ(View().signInPage, "https://other.example.org/login");
        EXPECT_TRUE(Contains(View().signInText, "not opened")) << View().signInText;
        EXPECT_TRUE(gOpened.empty());

        Run(EditorCommandIds::kTodoSignInCancel);
        Settle();
        _store->SetLoginStart(200, Format(R"({{"url": "http://other.example.org/login", "code": "{}", "secret": "{}", "expiresIn": 600, "interval": 5}})", kTodoTestCode, kTodoTestSecret));
        Run(EditorCommandIds::kTodoSignIn);
        Settle();

        EXPECT_TRUE(View().signInRunning);
        EXPECT_EQ(View().signInCode, kTodoTestCode);
        EXPECT_TRUE(View().signInPage.empty());
        EXPECT_TRUE(View().signInPage.empty());
        EXPECT_TRUE(gOpened.empty());
    }

    TEST_F(TodoPanelModelTest, APageThatCannotBeOpenedIsNoStopAndTheLineSaysToOpenItByHand) {
        gOpenFailure = "The page could not be opened: no browser";
        OpenSignedOut();

        ASSERT_NO_FATAL_FAILURE(PressSignIn());

        EXPECT_TRUE(View().signInRunning);
        EXPECT_EQ(View().signInCode, kTodoTestCode);
        EXPECT_TRUE(Contains(View().signInText, "no browser")) << View().signInText;
        EXPECT_TRUE(Contains(View().signInText, "by hand") || Contains(View().signInText, "in a browser")) << View().signInText;
        EXPECT_EQ(gOpened.size(), 1U);
    }

    TEST_F(TodoPanelModelTest, AllowingTheCodeSignsTheTabInAndLeavesNothingOfTheFlowInTheView) {
        OpenSignedOut();
        ASSERT_NO_FATAL_FAILURE(PressSignIn());
        _store->PushLoginPoll(200, TodoFakeTransport::AllowedBody());

        Wait(7);

        EXPECT_EQ(TodoSession::GetInstance().GetState(), TodoState::Ready);
        EXPECT_FALSE(View().showSignIn);
        EXPECT_FALSE(View().signInRunning);
        EXPECT_TRUE(View().signInCode.empty());
        EXPECT_TRUE(View().signInPage.empty());
        EXPECT_TRUE(View().signInPage.empty());
        EXPECT_TRUE(View().signInText.empty());
        EXPECT_EQ(View().stateText, Format("Signed in as {} at {}", kTodoTestPerson, kAddress));
        EXPECT_EQ(View().stateStyle, PanelTextStyle::Success);
        EXPECT_TRUE(View().notice.empty());
        EXPECT_TRUE(IsPrivateFile((User() / kTodoLoginFile).View()));
        ExpectNoSecretInTheView();
        _store->ExpectTokenOnlyWhereItBelongs();
    }

    TEST_F(TodoPanelModelTest, AFailedSignInKeepsItsSentenceUntilTheNextPress) {
        _store->SetLoginStart(403, R"({"detail": "sign-in is off here"})");
        OpenSignedOut();

        ASSERT_NO_FATAL_FAILURE(PressSignIn());

        EXPECT_FALSE(View().signInRunning);
        EXPECT_TRUE(Contains(View().signInText, "sign-in is off here")) << View().signInText;
        EXPECT_EQ(View().signInStyle, PanelTextStyle::Error);
        EXPECT_TRUE(View().canSignIn);
        Wait(10);
        EXPECT_TRUE(Contains(View().signInText, "sign-in is off here"));

        _store->SetLoginStart(200, Format(R"({{"url": "{}", "code": "{}", "secret": "{}", "expiresIn": 600, "interval": 5}})", kTodoTestPage, kTodoTestCode, kTodoTestSecret));
        Run(EditorCommandIds::kTodoSignIn);
        Settle();
        EXPECT_TRUE(View().signInRunning);
        EXPECT_FALSE(Contains(View().signInText, "sign-in is off here"));
    }

    TEST_F(TodoPanelModelTest, CancelAndAPanelCloseEndTheFlowAndClearTheView) {
        OpenSignedOut();
        ASSERT_NO_FATAL_FAILURE(PressSignIn());
        ASSERT_TRUE(View().signInRunning);

        Run(EditorCommandIds::kTodoSignInCancel);
        Settle();
        EXPECT_FALSE(View().signInRunning);
        EXPECT_TRUE(View().signInCode.empty());
        EXPECT_TRUE(View().signInPage.empty());
        EXPECT_TRUE(View().signInText.empty());
        EXPECT_TRUE(View().canSignIn);
        const size_t asked = _store->GetSeen().size();
        Wait(20);
        EXPECT_EQ(_store->GetSeen().size(), asked) << "nothing polls after a cancel";

        Run(EditorCommandIds::kTodoSignIn);
        Settle();
        ASSERT_TRUE(View().signInRunning);
        _model->OnOpenChanged(false);
        _model->Update();
        EXPECT_EQ(TodoSession::GetInstance().GetSignIn().GetPhase(), TodoSignInPhase::Cancelled);
        EXPECT_FALSE(View().signInRunning);
        EXPECT_TRUE(View().signInCode.empty());
        EXPECT_EQ(View().loginAddress, kAddress) << "the address stays in the field";
    }

    TEST_F(TodoPanelModelTest, ASettledFrameOfARunningSignInAllocatesNothing) {
        OpenSignedOut();
        ASSERT_NO_FATAL_FAILURE(PressSignIn());
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSettleFrames; ++i) {
                _model->Update();
            }
        });
    }

}  // namespace BECore::Tests
