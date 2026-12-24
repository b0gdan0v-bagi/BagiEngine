#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/SceneClickControl.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <Events/SDLEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kOutputWidth = 800.0f;
        constexpr float kOutputHeight = 600.0f;
        constexpr uint32_t kOtherPointer = 5;
        constexpr Vec3 kTileSize{1.0f, 0.5f, 1.0f};

        // Looks straight down from 10 units with a vertical angle of 90 degrees: +X is right on the picture and +Z is down
        constexpr const char* kEye = R"(<node name="Eye"><components>
            <component type="TransformComponent" y="10"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="50"/>
        </components></node>)";

        String Clickable(StringView action) {
            return Format(R"(<component type="Clickable3DComponent" actionName="{}"/>)", action);
        }

        /// A box at @p position; with an @p action it is clickable
        String Tile(StringView name, const Vec3& position, StringView action = {}, const Vec3& size = kTileSize) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/>)"
                          R"(<component type="MeshRendererComponent"><size x="{}" y="{}" z="{}"/></component>{}</components></node>)",
                          name, position.x, position.y, position.z, size.x, size.y, size.z, action.empty() ? String() : Clickable(action));
        }

        /// A node of @p components with @p children below it
        String Group(StringView name, StringView components, StringView children) {
            return Format(R"(<node name="{}"><components>{}</components><children>{}</children></node>)", name, components, children);
        }

        /// The mouse presses that no handler took
        class RawPresses : public SubscriptionHolder {
        public:
            RawPresses() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &RawPresses::OnDown>(this);
            }

            int count = 0;
            uint8_t button = 0;
            uint32_t which = 0;

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent& event) {
                ++count;
                button = event.button.button;
                which = event.button.which;
            }
        };

        /// Removes @p node from @p scene on the first action
        class NodeTaker : public SubscriptionHolder {
        public:
            NodeTaker(Scene& scene, SceneNode& node) : _scene(scene), _node(&node) {
                Subscribe<InputEvents::ActionEvent, &NodeTaker::OnAction>(this);
            }

        private:
            void OnAction(const InputEvents::ActionEvent&) {
                if (_node != nullptr) {
                    _scene.GetRootNode().RemoveChild(_node);
                    _node = nullptr;
                }
            }

            Scene& _scene;
            SceneNode* _node = nullptr;
        };

    }  // namespace

    class SceneClickControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->width = kOutputWidth;
            _renderer->height = kOutputHeight;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            RegisterSceneClickControl(_service, [this] { return _manager ? _manager->GetActiveScene() : nullptr; });
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void LoadUndrawn(StringView nodes) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Table"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes)));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
        }

        /// A drawn scene of the camera of kEye and @p nodes
        void Load(StringView nodes) {
            ASSERT_NO_FATAL_FAILURE(LoadUndrawn(Format("{}{}", kEye, nodes)));
            Draw();
        }

        void Draw() {
            _manager->DrawAll();
        }

        Scene& GetTable() const {
            return Require(_manager->GetActiveScene());
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetTable().GetRootNode(), name));
        }

        ControlReply Call(StringView paramsText) {
            return CallControlText(_service, ++_nextId, "scene_click", paramsText);
        }

        ControlReply Click(StringView path) {
            return Call(Format(R"({{"node":"{}"}})", path));
        }

        static StringView TakenBy(const ControlReply& reply, String& storage) {
            storage = StringOf(reply.Result(), "takenBy");
            return storage;
        }

        /// `not_clickable` whose message holds @p reason, and nothing was pressed
        void ExpectRefused(StringView path, StringView reason) {
            const ActionLog actions;
            const RawPresses raw;
            const ControlReply reply = Click(path);
            EXPECT_EQ(reply.ErrorCode(), "not_clickable") << reply.Text().data();
            EXPECT_NE(reply.ErrorMessage().find(String(reason)), String::npos) << reply.ErrorMessage().c_str();
            EXPECT_EQ(actions.Total(), 0u);
            EXPECT_EQ(raw.count, 0);
        }

        ControlService _service;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        int64_t _nextId = 0;
    };

    TEST_F(SceneClickControlTest, ANodeNamedByPathOrByIdIsClickedOnce) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Tile("Left", {-3.0f, 0.0f, 0.0f}, "Left"), Tile("Right", {3.0f, 0.0f, 0.0f}, "Right"))));
        const ActionLog actions;
        const auto id = static_cast<int64_t>(Node("Right").GetRuntimeId());
        String text;

        const ControlReply byPath = Click("Left");
        ASSERT_TRUE(byPath.IsOk()) << byPath.Text().data();
        EXPECT_EQ(BoolOf(byPath.Result(), "consumed"), true);
        EXPECT_EQ(TakenBy(byPath, text), "node");
        EXPECT_EQ(StringOf(byPath.Result(), "node"), "Left");
        EXPECT_EQ(IntOf(byPath.Result(), "id"), static_cast<int64_t>(Node("Left").GetRuntimeId()));
        EXPECT_LT(NumberOf(byPath.Result(), "outputX"), kOutputWidth * 0.5);
        EXPECT_EQ(actions.LastAction().ToStringView(), "Left");
        EXPECT_EQ(actions.LastNode(), Node("Left").GetNodeId());

        const ControlReply byId = Call(Format(R"({{"node":{}}})", id));
        ASSERT_TRUE(byId.IsOk()) << byId.Text().data();
        EXPECT_EQ(StringOf(byId.Result(), "node"), "Right");
        EXPECT_GT(NumberOf(byId.Result(), "outputX"), kOutputWidth * 0.5);
        EXPECT_EQ(actions.LastAction().ToStringView(), "Right");
        EXPECT_EQ(actions.Total(), 2u);
    }

    TEST_F(SceneClickControlTest, TheClickIsATouchOfTheNode) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {}, "Take")));
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("tool");

        _service.Post(MakeRequestText(1, "scene_click", R"({"node":"Tile"})"), [](const String&) {}, client);
        _service.Drain();

        ASSERT_EQ(_service.Touches().Size(), 1u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, Node("Tile").GetRuntimeId());
        ASSERT_GT(_service.Activity().Size(), 0u) << "the method is not quiet";
    }

    TEST_F(SceneClickControlTest, APartlyCoveredNodeIsClickedWhereItShows) {
        // A small box floats over the middle of the tile
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Tile("Tile", {}, "Take"), Tile("Chip", {0.0f, 1.0f, 0.0f}, "Chip", {0.2f, 0.2f, 0.2f}))));
        const ActionLog actions;
        String text;

        const ControlReply reply = Click("Tile");

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(TakenBy(reply, text), "node");
        EXPECT_EQ(actions.LastAction().ToStringView(), "Take");
        EXPECT_EQ(actions.Total(), 1u);
    }

    TEST_F(SceneClickControlTest, APartlyCoveredBallIsClickedWhereItShows) {
        // Two bars cross over the ball, so it shows only between them: toward what a box would have as corners
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", Tile("Ball", {}, "Take", {2.0f, 2.0f, 2.0f}), Tile("AlongX", {0.0f, 1.5f, 0.0f}, "Bar", {4.0f, 0.1f, 0.4f}),
                                            Tile("AlongZ", {0.0f, 1.5f, 0.0f}, "Bar", {0.4f, 0.1f, 4.0f}))));
        MeshRendererComponent& mesh = Require(Node("Ball").GetComponent<MeshRendererComponent>());
        mesh._radius = 1.0f;
        const ActionLog actions;

        for (const MeshShape shape : {MeshShape::RoundedBox, MeshShape::Sphere}) {
            mesh._shape = shape;
            Draw();

            const ControlReply reply = Click("Ball");

            ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
            EXPECT_EQ(actions.LastAction().ToStringView(), "Take");
        }
        EXPECT_EQ(actions.Total(), 2u);
    }

    TEST_F(SceneClickControlTest, ANodeThatShowsNowhereIsRefusedAndNothingIsPressed) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}{}", Tile("Under", {}, "Under"), Tile("Lid", {0.0f, 1.0f, 0.0f}, "Lid", {3.0f, 0.5f, 3.0f}), Tile("Far", {200.0f, 0.0f, 0.0f}, "Far"),
                                            Tile("Deep", {-50.0f, -100.0f, 0.0f}, "Deep"), Tile("Unseen", {-5.0f, 0.0f, 0.0f}, "Unseen"), Tile("Asleep", {5.0f, 0.0f, 0.0f}, "Asleep"),
                                            Tile("Flat", {0.0f, 0.0f, 5.0f}, "Flat", {0.0f, 0.0f, 0.0f}), Group("Empty", Clickable("Empty"), ""))));
        Node("Unseen").SetVisible(false);
        Require(Node("Asleep").GetComponent<MeshRendererComponent>()).SetEnabled(false);
        Draw();

        ExpectRefused("Under", "covered: the mesh of node 'Lid'");
        ExpectRefused("Far", "off the screen");
        ExpectRefused("Deep", "near and far planes");
        ExpectRefused("Unseen", "hidden");
        ExpectRefused("Asleep", "disabled");
        ExpectRefused("Flat", "draws nothing");
        ExpectRefused("Empty", "no mesh");
    }

    TEST_F(SceneClickControlTest, ASceneThatNeverDrewOrHasNoCameraIsRefused) {
        ASSERT_NO_FATAL_FAILURE(LoadUndrawn(Format("{}{}", kEye, Tile("Tile", {}, "Take"))));
        ExpectRefused("Tile", "`step` a frame first");

        Require(Node("Eye").GetComponent<Camera3DComponent>()).SetEnabled(false);
        Draw();
        ExpectRefused("Tile", "no camera");
    }

    TEST_F(SceneClickControlTest, TheMeshesOfANodeStopAtANodeWithATargetOfItsOwn) {
        const String shared = Group("Hand", Clickable("Hand"), Tile("Part", {-3.0f, 0.0f, 0.0f}));
        const String split = Group("Row", "", Tile("Own", {3.0f, 0.0f, 0.0f}, "Own"));
        const String bare = Group("Heap", "", Tile("Stone", {}));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", shared, split, bare)));
        const ActionLog actions;
        String text;

        // A target serves the meshes below it, and either node reaches it
        for (const StringView path : {StringView("Hand"), StringView("Hand/Part")}) {
            const ControlReply reply = Click(path);
            ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
            EXPECT_EQ(TakenBy(reply, text), "node");
            EXPECT_EQ(actions.LastAction().ToStringView(), "Hand");
        }
        ExpectRefused("Row", "no mesh or model of its own");
        const ControlReply heap = Click("Heap");
        ASSERT_TRUE(heap.IsOk()) << heap.Text().data();
        EXPECT_EQ(TakenBy(heap, text), "none");
        EXPECT_EQ(actions.Total(), 2u);
    }

    TEST_F(SceneClickControlTest, AMeshWithNoTargetGivesTheGameTheRawPress) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Stone", {})));
        const RawPresses raw;
        String text;

        const ControlReply reply = Call(Format(R"({{"node":"Stone","button":"right","which":{}}})", kOtherPointer));

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(BoolOf(reply.Result(), "consumed"), false);
        EXPECT_EQ(TakenBy(reply, text), "none");
        EXPECT_EQ(raw.count, 1);
        EXPECT_EQ(raw.button, SDL_BUTTON_RIGHT);
        EXPECT_EQ(raw.which, kOtherPointer);
    }

    TEST_F(SceneClickControlTest, ACanvasOverTheNodeTakesTheClick) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format(R"({}<node name="Canvas"><components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"/></components></node>)", Tile("Tile", {}, "Take"))));
        auto sheet = New<UIElement>();
        sheet->style.rect.x = UILength::Px(0.0f);
        sheet->style.rect.y = UILength::Px(0.0f);
        sheet->style.rect.width = UILength::Px(kOutputWidth);
        sheet->style.rect.height = UILength::Px(kOutputHeight);
        sheet->blocksInput = true;
        UICanvasComponent& canvas = Require(Node("Canvas").GetComponent<UICanvasComponent>());
        canvas.GetRoot().children.push_back(sheet);
        canvas.Invalidate();
        Draw();
        const ActionLog actions;
        String text;

        const ControlReply reply = Click("Tile");

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(BoolOf(reply.Result(), "consumed"), true);
        EXPECT_EQ(TakenBy(reply, text), "other");
        EXPECT_EQ(actions.Total(), 0u);
    }

    TEST_F(SceneClickControlTest, AClickThatRemovesItsNodeIsStillAnswered) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {}, "Take")));
        const uint64_t id = Node("Tile").GetRuntimeId();
        const NodeTaker taker(GetTable(), Node("Tile"));

        const ControlReply reply = Click("Tile");

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(IntOf(reply.Result(), "id"), static_cast<int64_t>(id));
        EXPECT_EQ(StringOf(reply.Result(), "node"), "Tile");
        EXPECT_EQ(FindNodeBelow(GetTable().GetRootNode(), "Tile"), nullptr);
    }

    TEST_F(SceneClickControlTest, ABadRequestPressesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {}, "Take")));
        const ActionLog actions;
        const RawPresses raw;

        for (const StringView params : {StringView(R"({})"), StringView(R"({"node":0})"), StringView(R"({"node":"Tile[x\\"})"), StringView(R"({"node":"Tile","button":"x"})"),
                                        StringView(R"({"node":"Tile","button":1})"), StringView(R"({"node":"Tile","which":-1})"), StringView(R"({"node":"Tile","which":4294967296})")}) {
            EXPECT_EQ(Call(params).ErrorCode(), "invalid_params") << params.data();
        }
        EXPECT_EQ(Click("Nobody").ErrorCode(), "node_not_found");
        EngineEnvironment::UseSceneManager({});
        _manager.Reset();
        EXPECT_EQ(Click("Tile").ErrorCode(), "no_scene");
        EXPECT_EQ(actions.Total(), 0u);
        EXPECT_EQ(raw.count, 0);
    }

}  // namespace BECore::Tests
