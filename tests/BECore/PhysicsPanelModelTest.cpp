// The Physics panel: its model over the active scene's physics world, and the shipped PhysicsPanel.xml in an ImGui context with no backend.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/RefCounted/New.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Events/RenderEvents.h>
#include <Physics/PhysicsSimulation.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PhysicsPanel/PhysicsPanelModel.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr int kWarmedSteps = 8;
        constexpr StringView kAddress = "ws://127.0.0.1:8765";

        /// The switch of the process and the play session are put back after every case
        class PhysicsPanelTest : public PhysicsSceneTest {
        protected:
            void SetUp() override {
                PhysicsSceneTest::SetUp();
                Simulation().SetPaused(false);
            }

            void TearDown() override {
                Simulation().SetPaused(false);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                PhysicsSceneTest::TearDown();
            }

            static PhysicsSimulation& Simulation() {
                return PhysicsSimulation::GetInstance();
            }

            /// A ball above a floor in the active scene, its world built and stepped
            void LoadRunning() {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));
                EngineEnvironment::UseSceneManager(_manager);
                Step(kWarmedSteps);
            }
        };

        class PhysicsPanelModelTest : public PhysicsPanelTest {
        protected:
            void SetUp() override {
                PhysicsPanelTest::SetUp();
                _model = New<PhysicsPanelModel>();
                _model->Initialize();
            }

            void TearDown() override {
                _model.Reset();
                PhysicsPanelTest::TearDown();
            }

            const PhysicsPanelView& Updated() {
                _model->Update();
                return _model->GetView();
            }

            void Run(PoolString command) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), {}));
            }

            IntrusivePtr<PhysicsPanelModel> _model;
        };

    }  // namespace

    TEST_F(PhysicsPanelModelTest, TheViewFollowsABuiltAndAnUnbuiltWorld) {
        EXPECT_TRUE(Updated().noWorld);
        EXPECT_FALSE(Updated().hasWorld);

        ASSERT_NO_FATAL_FAILURE(LoadRunning());

        EXPECT_TRUE(Updated().hasWorld);
        EXPECT_FALSE(Updated().noWorld);
        EXPECT_EQ(Updated().bodies, "Bodies: 2");
        EXPECT_EQ(Updated().awakeBodies, "Awake bodies: 1");
        EXPECT_EQ(Updated().contacts, "Contacts: 0");
        EXPECT_TRUE(StringView(Updated().stepTime).starts_with("Step time: "));

        Step(kSettleSteps);
        EXPECT_EQ(Updated().awakeBodies, "Awake bodies: 0");
        EXPECT_EQ(Updated().contacts, "Contacts: 1");

        EngineEnvironment::UseSceneManager({});
        EXPECT_TRUE(Updated().noWorld);
        EXPECT_FALSE(Updated().hasWorld);
    }

    TEST_F(PhysicsPanelModelTest, ThePauseCommandFlipsTheSwitchWithAndWithoutAWorld) {
        Run(EditorCommandIds::kPhysicsPause);
        EXPECT_TRUE(Simulation().IsPaused());
        EXPECT_TRUE(_model->GetView().paused);

        Run(EditorCommandIds::kPhysicsPause);
        EXPECT_FALSE(Simulation().IsPaused());
        EXPECT_FALSE(_model->GetView().paused);
    }

    TEST_F(PhysicsPanelModelTest, AStepIsDoneAtTheNextFrameAndNotInsideTheCommand) {
        ASSERT_NO_FATAL_FAILURE(LoadRunning());
        Run(EditorCommandIds::kPhysicsPause);
        EXPECT_TRUE(Updated().canStep);
        const uint64_t steps = Physics().GetStepCount();

        Run(EditorCommandIds::kPhysicsStep);
        EXPECT_EQ(Physics().GetStepCount(), steps);

        RenderEvents::NewFrameEvent::Emit();
        EXPECT_EQ(Physics().GetStepCount(), steps + 1);
        RenderEvents::NewFrameEvent::Emit();
        EXPECT_EQ(Physics().GetStepCount(), steps + 1);
    }

    TEST_F(PhysicsPanelModelTest, AStepAskedForWhileEditingOrNotPausedIsNeverDone) {
        ASSERT_NO_FATAL_FAILURE(LoadRunning());
        const uint64_t steps = Physics().GetStepCount();

        EXPECT_FALSE(Updated().canStep);
        Run(EditorCommandIds::kPhysicsStep);
        Simulation().SetPaused(true);
        RenderEvents::NewFrameEvent::Emit();
        EXPECT_EQ(Physics().GetStepCount(), steps);

        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_FALSE(Updated().canStep);
        Run(EditorCommandIds::kPhysicsStep);
        CoreManager::GetPlaySession().Reset();
        RenderEvents::NewFrameEvent::Emit();
        EXPECT_EQ(Physics().GetStepCount(), steps);
    }

    TEST_F(PhysicsPanelModelTest, AStopDropsTheStepThatWaitsForTheFrame) {
        ASSERT_NO_FATAL_FAILURE(LoadRunning());
        Simulation().SetPaused(true);
        const uint64_t steps = Physics().GetStepCount();

        Run(EditorCommandIds::kPhysicsStep);
        ScenesWillRestoreEvent::Emit();
        RenderEvents::NewFrameEvent::Emit();

        EXPECT_EQ(Physics().GetStepCount(), steps);
    }

    TEST_F(PhysicsPanelModelTest, InRemoteModeTheViewSaysNothingOfTheLocalPhysicsAndNoCommandTouchesIt) {
        ASSERT_NO_FATAL_FAILURE(LoadRunning());
        Simulation().SetPaused(true);
        const uint64_t steps = Physics().GetStepCount();
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        const PhysicsPanelView& view = Updated();
        EXPECT_FALSE(view.local);
        EXPECT_FALSE(view.paused);
        EXPECT_FALSE(view.canStep);
        EXPECT_FALSE(view.hasWorld);
        EXPECT_FALSE(view.noWorld);

        Run(EditorCommandIds::kPhysicsStep);
        Run(EditorCommandIds::kPhysicsPause);
        RenderEvents::NewFrameEvent::Emit();

        EXPECT_TRUE(Simulation().IsPaused());
        EXPECT_EQ(Physics().GetStepCount(), steps);
    }

    TEST_F(PhysicsPanelModelTest, TheModelResumesThePhysicsWhenItDies) {
        Run(EditorCommandIds::kPhysicsPause);

        _model.Reset();

        EXPECT_FALSE(Simulation().IsPaused());
    }

    TEST_F(PhysicsPanelModelTest, AFrameWithNothingNewAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadRunning());
        Simulation().SetPaused(true);
        _model->Update();

        ExpectNoAllocations([&] { _model->Update(); });
    }

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr StringView kPanelConfigName = "PhysicsPanel";

        /// The shipped asset hosted by a real `AssetPanelWidget`, which is what ties its buttons and bindings to the model
        class PhysicsPanelAssetTest : public PhysicsPanelTest {
        protected:
            void SetUp() override {
                PhysicsPanelTest::SetUp();
                ASSERT_TRUE(_configFiles.Mount(MountPoints::config, AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels")));
                _configs.Initialize();

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                ImGui::GetPlatformIO().Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) { Clipboard() = text; };
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                _widget = New<AssetPanelWidget>();
                _widget->SetConfigManager(_configs);
                _widget->SetAsset(kPanelConfigName);
                const UniquePtr<IDeserializer> deserializer = _configs.CreateDeserializer(PoolString::Intern(kPanelConfigName));
                ASSERT_TRUE(deserializer);
                ASSERT_TRUE(_widget->Initialize(*deserializer));
                ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            }

            void TearDown() override {
                _widget.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                PhysicsPanelTest::TearDown();
            }

            static String& Clipboard() {
                static String text;
                return text;
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                _widget->Update();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            /// The text the panel's window draws in one frame
            String DrawnText() {
                Clipboard().clear();
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                // The log ends with the first window that ends, which is the panel's
                ImGui::LogToClipboard();
                _widget->Update();
                ImGui::Render();
                return Clipboard();
            }

            void Click(StringView part) {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        ImGuiIO& io = ImGui::GetIO();
                        io.AddMousePosEvent(item.CenterX(), item.CenterY());
                        Frame();
                        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                        Frame();
                        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                        Settle();
                        return;
                    }
                }
                FAIL() << "no item " << String(part).c_str();
            }

            FileSystem _configFiles;
            ConfigManager _configs{_configFiles};
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _widget;
        };

    }  // namespace

    TEST_F(PhysicsPanelAssetTest, ItsCommandShowsTheNumbersAndItsButtonsPauseAndStep) {
        ASSERT_NO_FATAL_FAILURE(LoadRunning());
        EditorCommandEvent::Emit(EditorCommandIds::kViewPhysics);
        Settle();
        const String shown = DrawnText();
        for (const char* const part : {"Bodies: 2", "Awake bodies: 1", "Contacts: 0", "Step time: "}) {
            EXPECT_NE(shown.find(part), String::npos) << part << " in: " << shown.c_str();
        }
        const uint64_t steps = Physics().GetStepCount();

        ASSERT_NO_FATAL_FAILURE(Click("Pause"));
        EXPECT_TRUE(Simulation().IsPaused());
        ASSERT_NO_FATAL_FAILURE(Click("Step"));
        RenderEvents::NewFrameEvent::Emit();

        EXPECT_EQ(Physics().GetStepCount(), steps + 1);
    }

}  // namespace BECore::Tests
