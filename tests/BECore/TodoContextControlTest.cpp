// `editor_context` and `TodoContextSource`: the method answers what the Todo tab's form attaches, from the same source, at the call.

#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/RefCounted/New.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/TodoFakeTransport.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Todo/TodoContextControl.h>
#include <Widgets/Todo/TodoContextSource.h>
#include <Widgets/Todo/TodoPanelModel.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Viewport/ViewportCapture.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAddress = "https://todo.example.org";
        constexpr StringView kMethod = "editor_context";

        double FakeNow() {
            return 100.0;
        }

        PixelBuffer Image() {
            PixelBuffer image{2, 2, {}};
            image.rgba.resize(2 * 2 * 4);
            return image;
        }

        bool Has(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        class TodoContextControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                TodoSession::DestroyInstance();
                auto store = MakeUnique<TodoFakeTransport>();
                _store = store.get();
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

            /// A signed-in model that is open, registered on the test's own service
            void OpenModel() {
                TodoLogin login;
                login.url = String(kAddress);
                login.token = TodoSecret(String(kTodoTestToken));
                login.name = "Person";
                ASSERT_TRUE(WriteTodoLogin(Path(_folder.PathOf("user")), login).has_value());
                _model = New<TodoPanelModel>();
                _model->SetUserDirectory(Path(_folder.PathOf("user")));
                _model->SetHistory(&_history);
                _model->SetClock(&FakeNow);
                _model->SetControl(&_service);
                _model->Initialize();
                _model->OnOpenChanged(true);
                Settle();
            }

            void Settle() {
                for (int i = 0; i < 6; ++i) {
                    _model->Update();
                }
            }

            ControlReply Call() {
                return CallControlText(_service, 1, kMethod);
            }

            void SelectNode(StringView path) {
                SceneSelectedNode node;
                node.path = String(path);
                _host.selection.scene = "Main";
                _host.selection.count = 1;
                _host.selection.nodes.clear();
                _host.selection.nodes.push_back(node);
            }

            /// The `context` of the one entry the model queued, with the attach switch on
            String QueuedContext() {
                _store->SetOffline(true);
                auto& view = const_cast<TodoPanelView&>(_model->GetView());
                view.title = "Entry";
                view.body = "Body";
                const PoolString send = EditorCommandIds::kTodoSend;
                EXPECT_TRUE(_model->RunCommand(send.ToStringView(), {}));
                if (_model->GetOutbox().Items().size() != 1U) {
                    ADD_FAILURE() << "the entry was not queued";
                    return {};
                }
                return _model->GetOutbox().Items()[0].entry.context;
            }

            TestTempFolder _folder{"BagiTodoContextControlTest"};
            ScopedEditorVariable _editorDirectory;
            TodoFakeTransport* _store = nullptr;
            LogHistory _history{200};
            ProbeSceneEditorHost _host;
            SceneEditorHostHandle _hostHandle;
            ControlService _service;
            IntrusivePtr<TodoPanelModel> _model;
        };

    }  // namespace

    TEST_F(TodoContextControlTest, TheAnswerIsWhatTheFormQueuesForTheSameState) {
        OpenModel();
        SelectNode("Root/Ball");
        AssetSelectedEvent::Emit("config/Thing.xml"_intern);
        SaveViewportCapture(Image());
        _history.Add(LogLevel::Warning, "Something odd happened", LogSite{}, "12:00:00.000");
        Settle();

        const ControlReply reply = Call();
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const String queued = QueuedContext();

        EXPECT_EQ(String(reply.Result().Raw()), queued);
        for (StringView key : {"\"asset\":", "\"node\":", "\"scene\":", "\"screenshot\":", "\"log\":", "\"branch\":", "\"commit\":"}) {
            EXPECT_TRUE(Has(queued, key)) << String(key).c_str();
        }
    }

    TEST_F(TodoContextControlTest, NothingSelectedAndNoHostIsNoErrorAndHasNoNode) {
        OpenModel();
        for (int pass = 0; pass < 2; ++pass) {
            const ControlReply reply = Call();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            EXPECT_TRUE(reply.Result().IsObject());
            EXPECT_FALSE(reply.Result().Find("node").has_value());
            _hostHandle.Reset();
        }
    }

    TEST_F(TodoContextControlTest, TheSelectionIsReadAtTheCallNotAtTheLastEvent) {
        OpenModel();
        SelectNode("Root/A");
        EXPECT_TRUE(Has(Call().Result().Raw(), "Root/A"));

        SelectNode("Root/B");

        EXPECT_TRUE(Has(Call().Result().Raw(), "Root/B"));
    }

    TEST_F(TodoContextControlTest, TheAnswerHoldsNoTokenOfTheSignIn) {
        OpenModel();
        SelectNode("Root/Ball");

        const ControlReply reply = Call();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_FALSE(Has(reply.Result().Raw(), kTodoTestToken));
        // The branch is the checkout's own name and may hold any word
        for (const JsonMember member : reply.Result().Members()) {
            const Optional<StringView> key = member.key.Text();
            ASSERT_TRUE(key.has_value());
            EXPECT_FALSE(Has(*key, "token")) << String(*key).c_str();
            if (*key != "branch") {
                EXPECT_FALSE(Has(member.value.Raw(), "token")) << String(*key).c_str();
            }
        }
    }

    TEST_F(TodoContextControlTest, WithTheTabClosedAndSignedOutTheMethodStillAnswers) {
        _model = New<TodoPanelModel>();
        _model->SetUserDirectory(Path(_folder.PathOf("user")));
        _model->SetControl(&_service);
        _model->Initialize();

        const ControlReply reply = Call();

        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
    }

    TEST_F(TodoContextControlTest, AfterTheModelIsGoneTheMethodIsUnknown) {
        OpenModel();
        ASSERT_TRUE(Call().IsOk());

        _model.Reset();

        const ControlReply reply = Call();
        EXPECT_FALSE(reply.IsOk());
        EXPECT_EQ(reply.ErrorCode(), "unknown_method");
    }

    TEST_F(TodoContextControlTest, ASourceAnswersWithoutAModel) {
        TodoContextSource source;
        source.SetHistory(&_history);
        source.SetAsset("config/X.xml");
        RegisterTodoContextControl(_service, source);

        const ControlReply reply = Call();
        UnregisterTodoContextControl(_service);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(String(reply.Result().Raw()), source.GatherJson());
        EXPECT_TRUE(Has(reply.Result().Raw(), "config/X.xml"));
    }

}  // namespace BECore::Tests
