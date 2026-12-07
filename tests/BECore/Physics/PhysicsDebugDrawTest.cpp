// The debug draw of a physics scene: what it adds to a frame, where, in which colours

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <Common/RecordingRenderer.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/PhysicsDebugDraw.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        /// How far a vertex of a line may be from the edge it draws, in output pixels
        constexpr float kLineReach = 1.0f;

        /// A static box with its corner at (100, 50) of 80 by 40
        constexpr StringView kBox = R"(<node name="Box"><components><component type="TransformComponent" x="100" y="50"/><component type="RectComponent" width="80" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"/></components></node>)";

        bool IsColor(const Color& color, b2HexColor expected) {
            const uint32_t value = static_cast<uint32_t>(expected);
            return color.r == ((value >> 16) & 0xFF) && color.g == ((value >> 8) & 0xFF) && color.b == (value & 0xFF) && color.a == 255;
        }

        size_t CountColor(const Vector<GeometryVertex>& vertices, b2HexColor color) {
            return static_cast<size_t>(eastl::count_if(vertices.begin(), vertices.end(), [color](const GeometryVertex& vertex) { return IsColor(vertex.color, color); }));
        }

        /// Puts the switch of the process back as it was
        class ScopedDebugDraw {
        public:
            ScopedDebugDraw() : _before(PhysicsDebugDraw::GetInstance().GetOptions()) {
                PhysicsDebugDraw::GetInstance().GetOptions() = {};
                PhysicsDebugDraw::GetInstance().GetOptions().enabled = true;
            }
            ~ScopedDebugDraw() {
                PhysicsDebugDraw::GetInstance().GetOptions() = _before;
            }

            ScopedDebugDraw(const ScopedDebugDraw&) = delete;
            ScopedDebugDraw& operator=(const ScopedDebugDraw&) = delete;

            PhysicsDebugDrawOptions* operator->() const {
                return &PhysicsDebugDraw::GetInstance().GetOptions();
            }

        private:
            PhysicsDebugDrawOptions _before;
        };

        class PhysicsDebugDrawTest : public PhysicsSceneTest {
        protected:
            void SetUp() override {
                PhysicsSceneTest::SetUp();
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
            }

            void TearDown() override {
                PhysicsSceneTest::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// Draws the scene; the vertices of what that added to the frame, which is one geometry call or nothing
            Vector<GeometryVertex> Draw() {
                _renderer->ClearCalls();
                Main().Draw();
                if (_renderer->calls.empty()) {
                    return {};
                }
                EXPECT_EQ(_renderer->calls.size(), 1u);
                const DrawCall& call = _renderer->calls.front();
                EXPECT_EQ(call.kind, DrawKind::Geometry);
                EXPECT_EQ(call.texture, nullptr);
                return call.vertices;
            }

            b2BodyId Body(StringView node) const {
                return Physics().GetState().bodies.Get(Component<RigidBodyComponent>(node)).body;
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

    }  // namespace

    TEST_F(PhysicsDebugDrawTest, WhileOffItAddsNothingToTheFrame) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kBox)));
        Step();
        ASSERT_FALSE(PhysicsDebugDraw::GetInstance().GetOptions().enabled);

        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDrawTest, AShapeIsOutlinedWhereTheViewShowsItsNode) {
        const ScopedDebugDraw debug;
        // A view of 400 by 200 in an output of 800 by 600: twice the size, 100 pixels down
        ASSERT_NO_FATAL_FAILURE(LoadXml(SceneConfigText(Format("{}{}", kWorld, kBox), R"(viewWidth="400" viewHeight="200")")));
        Step();
        _renderer->TakeRenderCounters();

        const Vector<GeometryVertex> vertices = Draw();

        ASSERT_FALSE(vertices.empty());
        constexpr float kLeft = 200.0f;
        constexpr float kRight = 360.0f;
        constexpr float kTop = 200.0f;
        constexpr float kBottom = 280.0f;
        Array<size_t, 4> onEdge{};
        for (const GeometryVertex& vertex : vertices) {
            const Array<float, 4> distances{std::abs(vertex.x - kLeft), std::abs(vertex.x - kRight), std::abs(vertex.y - kTop), std::abs(vertex.y - kBottom)};
            bool found = false;
            for (size_t edge = 0; edge < distances.size(); ++edge) {
                if (distances[edge] <= kLineReach) {
                    ++onEdge[edge];
                    found = true;
                }
            }
            EXPECT_TRUE(found) << vertex.x << ", " << vertex.y;
            EXPECT_TRUE(vertex.x >= kLeft - kLineReach && vertex.x <= kRight + kLineReach && vertex.y >= kTop - kLineReach && vertex.y <= kBottom + kLineReach) << vertex.x << ", " << vertex.y;
        }
        for (const size_t count : onEdge) {
            EXPECT_GT(count, 0u);
        }
        EXPECT_EQ(_renderer->PeekRenderCounters().primitives, 0u);
    }

    TEST_F(PhysicsDebugDrawTest, StaticAwakeAndSleepingBodiesDifferInColour) {
        const ScopedDebugDraw debug;
        debug->contacts = false;
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, BallNode("Awake", 100.0f, 360.0f, R"(sleepAllowed="false")"), BallNode("Asleep", 500.0f, 360.0f))));
        Step(kSettleSteps);
        ASSERT_FALSE(Component<RigidBodyComponent>("Asleep").IsAwake());

        const Vector<GeometryVertex> vertices = Draw();

        // Above the floor each ball has its place to itself
        const auto colorOfBall = [&vertices](float left, b2HexColor color) {
            size_t others = 0;
            size_t same = 0;
            for (const GeometryVertex& vertex : vertices) {
                if (vertex.y < 390.0f && vertex.x >= left - 2.0f && vertex.x <= left + 42.0f) {
                    ++(IsColor(vertex.color, color) ? same : others);
                }
            }
            return same > 0 && others == 0;
        };
        EXPECT_TRUE(colorOfBall(100.0f, b2_colorPink));
        EXPECT_TRUE(colorOfBall(500.0f, b2_colorGray));
        EXPECT_GT(CountColor(vertices, b2_colorPaleGreen), 0u);
    }

    TEST_F(PhysicsDebugDrawTest, BoundsAndContactsAreLayersOfTheirOwn) {
        const ScopedDebugDraw debug;
        debug->contacts = false;
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, BallNode("Ball", 380.0f, 360.0f, R"(sleepAllowed="false")"))));
        Step(kStepsPerSecond);
        const size_t shapesOnly = Draw().size();

        debug->bounds = true;
        const Vector<GeometryVertex> bounded = Draw();
        EXPECT_GT(CountColor(bounded, b2_colorGold), 0u);
        EXPECT_EQ(bounded.size() - CountColor(bounded, b2_colorGold), shapesOnly);

        debug->bounds = false;
        debug->contacts = true;
        const Vector<GeometryVertex> touching = Draw();
        EXPECT_EQ(CountColor(touching, b2_colorGold), 0u);
        EXPECT_GT(CountColor(touching, b2_colorBlue), 0u);     // a point that stayed since the step before
        EXPECT_GT(CountColor(touching, b2_colorDimGray), 0u);  // its normal

        debug->contacts = false;
        EXPECT_EQ(Draw().size(), shapesOnly);
        debug->shapes = false;
        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDrawTest, AJointOfTheWorldShowsWithTheJointsAlone) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        debug->contacts = false;
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kBox, BallNode("Ball", 300.0f, 50.0f))));
        Step();
        ASSERT_TRUE(Draw().empty());
        b2DistanceJointDef joint = b2DefaultDistanceJointDef();
        joint.base.bodyIdA = Body("Box");
        joint.base.bodyIdB = Body("Ball");
        joint.length = 1.8f;
        b2CreateDistanceJoint(World(), &joint);

        EXPECT_FALSE(Draw().empty());

        debug->joints = false;
        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDrawTest, TheSoftwareRendererShowsTheOutline) {
        IntrusivePtr<SDLMainWindow> window = New<SDLMainWindow>();
        window->SetHeadless(true);
        if (!window->Initialize(kWindowConfig)) {
            GTEST_SKIP() << "no headless window";
        }
        IntrusivePtr<SDLRendererBackend> renderer = New<SDLRendererBackend>();
        if (!renderer->Initialize(*window)) {
            window->Destroy();
            GTEST_SKIP() << "no software renderer";
        }
        CoreManager::GetRendererManager().SetRenderer(renderer);
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kBox)));
        Step();

        Optional<CaptureResult> captured;
        renderer->Clear(Color{0, 0, 0, 255});
        Main().Draw();
        renderer->RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });
        renderer->Present();
        CoreManager::GetRendererManager().SetRenderer({});
        renderer->Destroy();
        window->Destroy();

        ASSERT_TRUE(captured && captured->has_value());
        const PixelBuffer& image = **captured;
        // A line along an axis covers a pixel or two beside the edge
        const auto showsNear = [&image](uint32_t x, uint32_t y, uint32_t dx, uint32_t dy) {
            for (uint32_t i = 0; i < 4; ++i) {
                const size_t at = (static_cast<size_t>(y + i * dy) * image.width + x + i * dx) * 4;
                if (IsColor(Color{image.rgba[at], image.rgba[at + 1], image.rgba[at + 2], image.rgba[at + 3]}, b2_colorPaleGreen)) {
                    return true;
                }
            }
            return false;
        };
        EXPECT_TRUE(showsNear(98, 70, 1, 0));  // the left edge
        EXPECT_TRUE(showsNear(178, 70, 1, 0));
        EXPECT_TRUE(showsNear(140, 48, 0, 1));  // the top
        EXPECT_TRUE(showsNear(140, 88, 0, 1));
    }

}  // namespace BECore::Tests
