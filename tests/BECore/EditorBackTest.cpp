#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/InputEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    TEST(EditorBackTest, APressClosesWhatIsOnTopThenAsksWhileSomethingIsUnsavedThenPasses) {
        EXPECT_EQ(DecideEditorBack(true, true), EditorBackAction::ClosePopup);
        EXPECT_EQ(DecideEditorBack(true, false), EditorBackAction::ClosePopup);
        EXPECT_EQ(DecideEditorBack(false, true), EditorBackAction::AskToQuit);
        EXPECT_EQ(DecideEditorBack(false, false), EditorBackAction::Pass);
    }

    namespace {

        class BackTaker : public SubscriptionHolder {
        public:
            BackTaker() {
                Subscribe<InputEvents::BackEvent, &BackTaker::OnBack>(this);
            }

        private:
            void OnBack(const InputEvents::BackEvent& /*event*/) {
                CoreManager::GetLifecycle().TakeBack();
            }
        };

    }  // namespace

    /// The real layout widget over a folder of its own in an ImGui context with no backend, and the lifecycle that the system's Back reaches
    class EditorBackWidgetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("EditorBack");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            EngineEnvironment::UseSceneManager(New<SceneManager>());

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280.0f, 720.0f);
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);

            _handlers = CoreManager::GetLifecycle().GetBackHandlerCount();
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            Frame();
        }

        void TearDown() override {
            _widget.Reset();
            EngineEnvironment::UseSceneManager({});
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            _variable.reset();
            RemoveDirectory(_directory);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        /// A press of Back and the frames that carry it out; false when the system is left to quit
        bool Back() {
            const bool taken = CoreManager::GetLifecycle().HandleBack();
            Frame();
            Frame();
            return taken;
        }

        /// The window of the popup on top; null with none open
        static const ImGuiWindow* TopPopup() {
            const ImGuiContext& context = *ImGui::GetCurrentContext();
            return context.OpenPopupStack.Size > 0 ? context.OpenPopupStack.back().Window : nullptr;
        }

        static bool IsAskingToQuit() {
            const ImGuiWindow* const popup = TopPopup();
            return popup != nullptr && StringView(popup->Name).ends_with("###quitUnsaved");
        }

        Path _directory;
        Optional<ScopedEditorVariable> _variable;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<EditorLayoutWidget> _widget;
        size_t _handlers = 0;
    };

    TEST_F(EditorBackWidgetTest, WithNothingOpenAndNothingUnsavedBackIsLeftToTheSystem) {
        EXPECT_FALSE(Back());
    }

    TEST_F(EditorBackWidgetTest, UnsavedEditsAreAskedAboutAndASecondPressCancels) {
        const EditorDocumentsHandle dirty = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& documents) { documents.emplace_back().dirty = true; });

        EXPECT_TRUE(Back());
        ASSERT_TRUE(IsAskingToQuit());

        EXPECT_TRUE(Back());
        EXPECT_EQ(TopPopup(), nullptr);
    }

    TEST_F(EditorBackWidgetTest, ASubscriberOfBackEventThatTakesThePressIsNotAskedOver) {
        const EditorDocumentsHandle dirty = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& documents) { documents.emplace_back().dirty = true; });
        BackTaker taker;

        EXPECT_TRUE(Back());
        EXPECT_EQ(TopPopup(), nullptr);
    }

    TEST_F(EditorBackWidgetTest, APopupThatIsNoModalIsClosedAndNothingElseHappens) {
        EditorCommandEvent::Emit(EditorCommandIds::kViewCommandPalette);
        Frame();
        Frame();
        ASSERT_NE(TopPopup(), nullptr);

        EXPECT_TRUE(Back());
        EXPECT_EQ(TopPopup(), nullptr);
    }

    TEST_F(EditorBackWidgetTest, TheHandlerGoesWithTheWidget) {
        _widget.Reset();
        EXPECT_EQ(CoreManager::GetLifecycle().GetBackHandlerCount(), _handlers);
    }

}  // namespace BECore::Tests
