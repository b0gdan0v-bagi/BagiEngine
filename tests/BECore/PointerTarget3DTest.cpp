#include "PointerTarget3DTest.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/Clickable3DComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <CoreSDL/SDLEvents.h>
#include <Generated/PointerTarget3DTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void PointerTarget3DTestComponent::Note(TargetScript* script, TargetCall call, const PointerEvent& event) {
        if (script == nullptr) {
            return;
        }
        script->log.push_back({call, event});
        if (script->hook) {
            script->hook(call);
        }
    }

    bool PointerTarget3DTestComponent::OnPointerPress(const PointerEvent& event) {
        const bool take = script != nullptr && script->takePress;  // read before the hook, which may destroy the component
        Note(script, TargetCall::Press, event);
        return take;
    }

    void PointerTarget3DTestComponent::OnPointerRelease(const PointerEvent& event) {
        Note(script, TargetCall::Release, event);
    }

    void PointerTarget3DTestComponent::OnPointerEnter(const PointerEvent& event) {
        Note(script, TargetCall::Enter, event);
    }

    void PointerTarget3DTestComponent::OnPointerExit(const PointerEvent& event) {
        Note(script, TargetCall::Exit, event);
    }

    void PointerTarget3DTestComponent::OnPointerDrag(const PointerEvent& event) {
        Note(script, TargetCall::Drag, event);
    }

    namespace {

        constexpr Vec2 kOutput{800.0f, 600.0f};
        constexpr float kEyeHeight = 10.0f;
        constexpr Vec3 kTileSize{1.0f, 0.5f, 1.0f};

        // Looks straight down from kEyeHeight with a vertical angle of 90 degrees: +X is right on the picture and +Z is down
        constexpr const char* kEye = R"(<node name="Eye"><components>
            <component type="TransformComponent" y="10"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="50"/>
        </components></node>)";

        /// Where the camera of kEye shows the point @p world
        Vec2 PixelOf(const Vec3& world) {
            const float pixelsPerUnit = kOutput.y * 0.5f / (kEyeHeight - world.y);
            return {kOutput.x * 0.5f + world.x * pixelsPerUnit, kOutput.y * 0.5f + world.z * pixelsPerUnit};
        }

        /// Where the middle of the top of a tile that stands at @p x on the table is shown
        Vec2 TopOfTileAt(float x) {
            return PixelOf({x, kTileSize.y * 0.5f, 0.0f});
        }

        const Vec2 kNowhere{20.0f, 20.0f};

        /// A tile at @p position; with an @p action it is clickable
        String Tile(StringView name, const Vec3& position, StringView action = {}) {
            const String clickable = action.empty() ? String() : String(Format(R"(<component type="Clickable3DComponent" actionName="{}"/>)", action));
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/>)"
                          R"(<component type="MeshRendererComponent"><size x="{}" y="{}" z="{}"/></component>{}</components></node>)",
                          name, position.x, position.y, position.z, kTileSize.x, kTileSize.y, kTileSize.z, clickable);
        }

        String SceneXml(StringView name, StringView nodes) {
            return Format(R"(<scene type="Scene" name="{}"><nodes>{}</nodes></scene>)", name, nodes);
        }

        /// The mouse events that no handler took
        class RawPresses : public SubscriptionHolder {
        public:
            RawPresses() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &RawPresses::OnDown>(this);
            }

            int count = 0;

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent&) {
                ++count;
            }
        };

        /// An interactive element of a canvas that counts its presses
        class PressProbe : public UIElement {
        public:
            void OnPress(float, float) override {
                ++presses;
            }

            int presses = 0;
        };

        bool Press(const Vec2& at) {
            return CoreManager::GetUIInput().DispatchMouseButtonDown(Button(at.x, at.y, true));
        }

        bool Release(const Vec2& at) {
            return CoreManager::GetUIInput().DispatchMouseButtonUp(Button(at.x, at.y, false));
        }

        bool Move(const Vec2& to, SDL_MouseButtonFlags held = 0) {
            return CoreManager::GetUIInput().DispatchMouseMotion(Motion(to.x, to.y, held));
        }

        /// A whole click; whether the press was taken
        bool Click(const Vec2& at) {
            const bool taken = Press(at);
            Release(at);
            return taken;
        }

    }  // namespace

    class PointerTarget3DTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->width = kOutput.x;
            _renderer->height = kOutput.y;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void LoadScenes(StringView scenes) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(Format("<SceneManager><scenes>{}</scenes></SceneManager>", scenes)));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
        }

        /// A drawn scene of the camera of kEye and @p nodes
        void Load(StringView nodes) {
            ASSERT_NO_FATAL_FAILURE(LoadScenes(SceneXml("Table", Format("{}{}", kEye, nodes))));
            Draw();
        }

        void Draw() {
            _manager->DrawAll();
        }

        Scene& GetTable() const {
            return *_manager->GetSceneByName("Table"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetTable().GetRootNode(), name));
        }

        /// Gives @p node a target that logs to @p script, and draws, as a target takes input only once it drew
        IntrusivePtr<PointerTarget3DTestComponent> AddTarget(StringView node, TargetScript& script) {
            auto target = New<PointerTarget3DTestComponent>();
            target->script = &script;
            Node(node).AddComponent(target);
            Draw();
            return target;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(PointerTarget3DTest, APressOnTheMeshEmitsTheActionOnceAndIsNotTheGames) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {}, "Take")));
        const ActionLog actions;
        const RawPresses raw;

        EXPECT_TRUE(Press(TopOfTileAt(0.0f)));
        EXPECT_TRUE(Release(TopOfTileAt(0.0f)));
        EXPECT_EQ(actions.Count("Take"), 1u);
        EXPECT_EQ(raw.count, 0);

        EXPECT_FALSE(Click(kNowhere));
        EXPECT_EQ(actions.Total(), 1u);
        EXPECT_EQ(raw.count, 1);
    }

    TEST_F(PointerTarget3DTest, TheNearerTileTakesThePress) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Tile("Lower", {}, "Lower"), Tile("Upper", {0.5f, 0.5f, 0.0f}, "Upper"))));
        const ActionLog actions;

        Click(PixelOf({0.25f, 0.75f, 0.0f}));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Upper");
        Click(PixelOf({-0.25f, 0.25f, 0.0f}));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Lower");
        EXPECT_EQ(actions.Total(), 2u);
    }

    TEST_F(PointerTarget3DTest, AMeshThatTakesNothingStillCoversWhatIsBehind) {
        // Over one tile a mesh without a target, over the other one whose target has no action
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", Tile("Left", {-3.0f, 0.0f, 0.0f}, "Left"), Tile("Bare", {-3.0f, 1.0f, 0.0f}), Tile("Right", {3.0f, 0.0f, 0.0f}, "Right"), Tile("Mute", {3.0f, 1.0f, 0.0f}))));
        Node("Mute").AddComponent(New<Clickable3DComponent>());
        Draw();
        const ActionLog actions;
        const RawPresses raw;

        EXPECT_FALSE(Click(PixelOf({-3.0f, 1.25f, 0.0f})));
        EXPECT_FALSE(Click(PixelOf({3.0f, 1.25f, 0.0f})));
        EXPECT_EQ(actions.Total(), 0u);
        EXPECT_EQ(raw.count, 2);
    }

    TEST_F(PointerTarget3DTest, ATargetCoversTheMeshesBelowItsNodeUntilOneHasItsOwn) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Hand"><components><component type="Clickable3DComponent" actionName="Hand"/></components><children>{}{}</children></node>)",
                                            Tile("Plain", {-3.0f, 0.0f, 0.0f}), Tile("Own", {3.0f, 0.0f, 0.0f}, "Own"))));
        const ActionLog actions;

        Click(TopOfTileAt(-3.0f));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Hand");
        Click(TopOfTileAt(3.0f));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Own");

        Require(Node("Own").GetComponent<Clickable3DComponent>()).SetEnabled(false);
        Draw();
        Click(TopOfTileAt(3.0f));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Hand");
        EXPECT_EQ(actions.Total(), 3u);
    }

    TEST_F(PointerTarget3DTest, EveryTwoDHandlerOverAMeshIsAskedFirst) {
        // The flat clickable and the canvas are on negative layers, which still are over the 3D pass
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"({}{}{}
            <node name="Flat" layer="-5"><components><component type="TransformComponent" x="290" y="280"/><component type="RectComponent" width="40" height="40"/>
                <component type="ClickableComponent" actionName="Flat"/></components></node>
            <node name="Canvas" layer="-10"><components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"/></components></node>)",
                                            Tile("Left", {-3.0f, 0.0f, 0.0f}, "Left"), Tile("Middle", {}, "Middle"), Tile("Right", {3.0f, 0.0f, 0.0f}, "Right"))));
        auto probe = New<PressProbe>();
        probe->style.rect.x = UILength::Px(470.0f);
        probe->style.rect.y = UILength::Px(280.0f);
        probe->style.rect.width = UILength::Px(40.0f);
        probe->style.rect.height = UILength::Px(40.0f);
        probe->interactive = true;
        probe->blocksInput = true;
        UICanvasComponent& canvas = Require(Node("Canvas").GetComponent<UICanvasComponent>());
        canvas.GetRoot().children.push_back(probe);
        canvas.Invalidate();
        Draw();
        const ActionLog actions;

        Click(TopOfTileAt(-3.0f));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Flat");
        Click(TopOfTileAt(3.0f));
        EXPECT_EQ(probe->presses, 1);
        EXPECT_EQ(actions.Total(), 1u);

        Click(TopOfTileAt(0.0f));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Middle") << "the canvas has nothing there";
    }

    TEST_F(PointerTarget3DTest, TheHoverEntersAndLeavesTileByTile) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", Tile("Left", {-3.0f, 0.0f, 0.0f}), Tile("Right", {3.0f, 0.0f, 0.0f}), Tile("Bare", {}))));
        TargetScript left;
        TargetScript right;
        AddTarget("Left", left);
        AddTarget("Right", right);

        EXPECT_TRUE(Move(TopOfTileAt(-3.0f)));
        EXPECT_EQ(left.Count(TargetCall::Enter), 1u);
        EXPECT_TRUE(Move(TopOfTileAt(3.0f)));
        EXPECT_EQ(left.Count(TargetCall::Exit), 1u);
        EXPECT_EQ(right.Count(TargetCall::Enter), 1u);
        EXPECT_FALSE(Move(TopOfTileAt(0.0f))) << "a mesh without a target";
        EXPECT_EQ(right.Count(TargetCall::Exit), 1u);
        EXPECT_EQ(left.log.size() + right.log.size(), 4u);
    }

    TEST_F(PointerTarget3DTest, AHeldPressKeepsItsDragAndReleaseOffTheMesh) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {})));
        TargetScript script;
        AddTarget("Tile", script);

        EXPECT_TRUE(Press(TopOfTileAt(0.0f)));
        EXPECT_TRUE(Move(kNowhere, SDL_BUTTON_LMASK));
        EXPECT_TRUE(Release(kNowhere));

        EXPECT_EQ(script.Count(TargetCall::Press), 1u);
        EXPECT_EQ(script.Count(TargetCall::Drag), 1u);
        EXPECT_EQ(script.Count(TargetCall::Release), 1u);
    }

    TEST_F(PointerTarget3DTest, ATargetThatIsNotThereTakesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes(Format("{}{}", SceneXml("Table", Format("{}{}", kEye, Tile("Tile", {}, "Take"))), SceneXml("Menu", ""))));
        Draw();
        const ActionLog actions;
        const Vec2 tile = TopOfTileAt(0.0f);
        const IntrusivePtr<Clickable3DComponent> clickable = Node("Tile").GetComponent<Clickable3DComponent>();
        ASSERT_TRUE(clickable);

        Node("Tile").SetVisible(false);
        Draw();
        EXPECT_FALSE(Click(tile));
        Node("Tile").SetVisible(true);
        Draw();

        clickable->SetEnabled(false);
        EXPECT_FALSE(Click(tile));
        clickable->SetEnabled(true);

        _manager->SetActiveScene("Menu"_intern);
        Draw();
        EXPECT_FALSE(Click(tile));
        _manager->SetActiveScene("Table"_intern);
        Draw();
        ASSERT_TRUE(Click(tile));

        // Taken out and still held: no draw in between
        Node("Tile").RemoveComponent("Clickable3DComponent"_intern);
        EXPECT_FALSE(Click(tile));
        EXPECT_EQ(actions.Total(), 1u);
    }

    TEST_F(PointerTarget3DTest, ACallbackMayRemoveItsNode) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Tile("Lower", {}), Tile("Upper", {0.0f, 0.5f, 0.0f}))));
        TargetScript lower;
        TargetScript upper;
        AddTarget("Lower", lower);
        AddTarget("Upper", upper);  // the later one of equal order is asked first
        upper.takePress = false;
        upper.hook = [this](TargetCall) { GetTable().GetRootNode().RemoveChild(&Node("Upper")); };

        // It declines and goes: what the others are asked about is the scene without it
        EXPECT_TRUE(Press(TopOfTileAt(0.0f)));
        EXPECT_EQ(upper.Count(TargetCall::Press), 1u);
        EXPECT_EQ(lower.Count(TargetCall::Press), 1u);
        EXPECT_TRUE(Release(TopOfTileAt(0.0f)));

        lower.hook = [this](TargetCall) { GetTable().GetRootNode().RemoveChild(&Node("Lower")); };
        EXPECT_TRUE(Move(TopOfTileAt(0.0f)));  // the enter takes the node away
        EXPECT_EQ(lower.Count(TargetCall::Enter), 1u);
        EXPECT_FALSE(Click(TopOfTileAt(0.0f)));
    }

    TEST_F(PointerTarget3DTest, AnActionThatSwitchesTheSceneEndsThere) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes(Format("{}{}", SceneXml("Table", Format("{}{}", kEye, Tile("Tile", {}, "Leave"))), SceneXml("Next", Format("{}{}", kEye, Tile("Tile", {}, "Arrive"))))));
        Draw();
        ActionLog actions;

        class Switcher : public SubscriptionHolder {
        public:
            explicit Switcher(SceneManager& manager) : _manager(manager) {
                Subscribe<InputEvents::ActionEvent, &Switcher::OnAction>(this);
            }

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                if (event.action.ToStringView() == "Leave") {
                    _manager.SetActiveScene("Next"_intern);
                }
            }

            SceneManager& _manager;
        } switcher(*_manager);

        EXPECT_TRUE(Click(TopOfTileAt(0.0f)));
        EXPECT_EQ(actions.Total(), 1u);
        Draw();
        EXPECT_TRUE(Click(TopOfTileAt(0.0f)));
        EXPECT_EQ(actions.LastAction().ToStringView(), "Arrive");
    }

    TEST_F(PointerTarget3DTest, AMovedTileIsPickedAtItsNewPlace) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {}, "Take")));
        const ActionLog actions;
        SceneSpatialSystem& system = *GetTable().FindSystem<SceneSpatialSystem>();
        ASSERT_TRUE(Click(TopOfTileAt(0.0f)));
        ASSERT_NE(system.FindTargetAt(TopOfTileAt(0.0f)), nullptr);

        Require(Node("Tile").FindTransform()).SetPosition({3.0f, 0.0f, 0.0f});

        // Outside a dispatch and in the next one: neither has the old answer
        EXPECT_EQ(system.FindTargetAt(TopOfTileAt(0.0f)), nullptr);
        EXPECT_FALSE(Click(TopOfTileAt(0.0f)));
        EXPECT_TRUE(Click(TopOfTileAt(3.0f)));
        EXPECT_EQ(actions.Total(), 2u);
    }

    TEST_F(PointerTarget3DTest, ADispatchHasANumberOfItsOwnAndAnotherAfterANestedOne) {
        class Reader : public IUIInputHandler {
        public:
            bool OnMouseWheel(const SDL_MouseWheelEvent&) override {
                before = CoreManager::GetUIInput().GetDispatchSerial();
                CoreManager::GetUIInput().DispatchMouseMotion(Motion(0.0f, 0.0f));
                after = CoreManager::GetUIInput().GetDispatchSerial();
                return true;
            }
            bool OnMouseMotion(const SDL_MouseMotionEvent&) override {
                nested = CoreManager::GetUIInput().GetDispatchSerial();
                return true;
            }

            Optional<uint64_t> before;
            Optional<uint64_t> nested;
            Optional<uint64_t> after;
        } reader;
        UIInput& input = CoreManager::GetUIInput();
        input.Register(reader, 0);

        input.DispatchMouseWheel(SDL_MouseWheelEvent{});
        input.Unregister(reader);

        EXPECT_FALSE(input.GetDispatchSerial());
        ASSERT_TRUE(reader.before && reader.nested && reader.after);
        EXPECT_NE(*reader.before, *reader.nested);
        EXPECT_NE(*reader.after, *reader.nested);
        EXPECT_NE(*reader.after, *reader.before);
    }

    TEST_F(PointerTarget3DTest, ClickAtOnTheTilesPixelEmitsItsAction) {
        ASSERT_NO_FATAL_FAILURE(Load(Tile("Tile", {2.0f, 0.0f, 1.0f}, "Take")));
        const ActionLog actions;
        ControlService service;
        RegisterInputControl(service);
        const Vec2 tile = PixelOf({2.0f, 0.25f, 1.0f});

        const ControlReply response = CallControlText(service, 1, "click_at", Format(R"({{"x":{},"y":{}}})", tile.x, tile.y));

        EXPECT_TRUE(BoolOf(response.Result(), "consumed").value_or(false));
        EXPECT_EQ(actions.Count("Take"), 1u);
    }

    TEST_F(PointerTarget3DTest, ADispatchAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", Tile("Left", {-3.0f, 0.0f, 0.0f}, "Left"), Tile("Middle", {}, "Middle"), Tile("Right", {3.0f, 0.0f, 0.0f}, "Right"))));
        const auto round = [] {
            for (const float x : {-3.0f, 0.0f, 3.0f}) {
                Move(TopOfTileAt(x));
                Click(TopOfTileAt(x));
            }
            Move(kNowhere);
        };
        round();  // the first one may grow what is kept

        ExpectNoAllocations(round);
    }

}  // namespace BECore::Tests
