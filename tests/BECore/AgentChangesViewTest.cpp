// The cards of what agents changed on screen (Widgets/Feedback/AgentChangesView), drawn in an ImGui context with no backend over a scene of its own.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/AgentChangesView.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{420.0f, 800.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;

        constexpr const char* kScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"/>
    <node name="Cell"/>
  </nodes></scene>
</scenes></SceneManager>)";

        struct RevealRecorder : public SubscriptionHolder {
            RevealRecorder() {
                Subscribe<SelectSceneNodeRequestEvent, &RevealRecorder::OnSelect>(this);
            }

            void OnSelect(const SelectSceneNodeRequestEvent& event) {
                nodes.push_back(event.node);
            }

            Vector<const SceneNode*> nodes;
        };

        class AgentChangesViewTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _history.Bind(*_scene);
                _history.SetAuthorSource([this] { return _author; });
                Changes().Connect({&_history, [this] { return _scene; }, nullptr, &_service.FileTouches()});
            }

            void TearDown() override {
                Changes().Reset();
                _manager.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }

            static AgentChanges& Changes() {
                return AgentChanges::GetInstance();
            }

            SceneNode& Node(const char* name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            void Layer(StringView author, const char* node, int32_t layer) {
                _author = String(author);
                ASSERT_TRUE(_history.SetNodeLayer(*_scene, Node(node), layer));
            }

            /// A file that the client `tool` made
            void MakeFile(const char* path) {
                _service.RegisterHandler("make", [this, path](ControlCall& call) {
                    _service.ReportFileTouch(path, ControlFileChange::PastUndo);
                    call.ReplyEmpty();
                });
                _service.Post(MakeRequestText(1, "make", "{}"), [](const String&) {}, _tool);
                _service.Drain();
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                Changes().Update();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kWindowSize);
                ImGui::Begin("Chat");
                _view.Draw(1.0f);
                ImGui::End();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            /// The @p index-th drawn item from the top whose label holds @p part; null when there are fewer
            const ImGuiItemRecord* Find(StringView part, size_t index = 0) {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && item.label != item.window && StringView(item.label).find(part) != StringView::npos && index-- == 0) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void Click(StringView part, size_t index = 0) {
                const ImGuiItemRecord* const item = Find(part, index);
                ASSERT_NE(item, nullptr) << String(part).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMouseButtonEvent(0, false);
                Frame();
                Settle();
            }

            ControlService _service;
            IntrusivePtr<ControlClient> _tool = _service.OpenLocalClient("tool");
            SceneEditHistory _history;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            String _author;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            AgentChangesView _view;
        };

    }  // namespace

    TEST_F(AgentChangesViewTest, NothingIsDrawnWithNothingPending) {
        Layer("editor", "Board", 1);
        Settle();

        EXPECT_EQ(Find("Keep"), nullptr);
        EXPECT_EQ(Find("##row"), nullptr);
    }

    TEST_F(AgentChangesViewTest, KeepTakesTheCardOffAndLeavesTheChange) {
        Layer("tool", "Board", 1);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("Keep"));

        EXPECT_TRUE(Changes().GetGroups().empty());
        EXPECT_EQ(Node("Board").GetLayer(), 1);
        EXPECT_EQ(Find("Keep"), nullptr);
    }

    TEST_F(AgentChangesViewTest, RevertTakesBackTheTopCardAndIsOffOnTheOneBelow) {
        Layer("first", "Board", 1);
        Layer("second", "Cell", 2);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("Revert", 1));
        EXPECT_EQ(Node("Board").GetLayer(), 1) << "a newer step is on top of this card";
        EXPECT_EQ(Changes().GetGroups().size(), 2u);

        ASSERT_NO_FATAL_FAILURE(Click("Revert"));
        EXPECT_EQ(Node("Cell").GetLayer(), 0);
        EXPECT_EQ(Changes().GetGroups().size(), 1u);
    }

    TEST_F(AgentChangesViewTest, AClickOnALineAsksToSelectItsNode) {
        Layer("tool", "Cell", 2);
        Settle();
        const RevealRecorder recorder;

        ASSERT_NO_FATAL_FAILURE(Click("##row"));

        ASSERT_EQ(recorder.nodes.size(), 1u);
        EXPECT_EQ(recorder.nodes[0], &Node("Cell"));
    }

    TEST_F(AgentChangesViewTest, AFileThatCanOnlyBeKeptIsKeptByItsButton) {
        MakeFile("assets/made.png");
        Settle();
        EXPECT_EQ(Find("Revert"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("Keep"));

        EXPECT_FALSE(Changes().HasPending());
    }

    TEST_F(AgentChangesViewTest, ASteadyFrameWithCardsAllocatesNothing) {
        Layer("tool", "Board", 1);
        MakeFile("assets/made.png");
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

}  // namespace BECore::Tests
