// The physics scene of `BagiDemo --physics` (config/SceneConfig.xml, Components/DemoShapeComponent.h): the shipped content under fixed steps, and
// what the demo draws of the shapes the engine has no renderer for.

#include <BECore/Application/CommandLine.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Demo/Components/DemoShapeComponent.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/Chain2DColliderComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsWorld2D.h>
#include <cmath>
#include <numbers>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    using BECore::Tests::DrawKind;
    using BECore::Tests::Require;

    namespace {

        constexpr int kSecond = 32;  // frames of kFrame
        constexpr float kTolerance = 0.01f;

        template <typename T>
        bool HasBelow(const SceneNode& node) {
            if (node.GetComponent<T>()) {
                return true;
            }
            return eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [](const auto& child) { return HasBelow<T>(*child); });
        }

        float DistanceToSegment(Vec2 point, Vec2 from, Vec2 to) {
            const Vec2 way = to - from;
            const Vec2 offset = point - from;
            const float along = eastl::clamp((offset.x * way.x + offset.y * way.y) / (way.x * way.x + way.y * way.y), 0.0f, 1.0f);
            const Vec2 miss = offset - way * along;
            return std::sqrt(miss.x * miss.x + miss.y * miss.y);
        }

    }  // namespace

    class DemoPhysicsTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            const auto arguments = CoreManager::GetCommandLine().GetArguments();
            _arguments.assign(arguments.begin(), arguments.end());
            const Vector<String> physicsFlag{String(DemoPhysicsNames::flag)};
            CoreManager::GetCommandLine().Set({physicsFlag.data(), physicsFlag.size()});

            ASSERT_NO_FATAL_FAILURE(LoadScene());
            ASSERT_EQ(GetScene().GetName(), DemoPhysicsNames::scene);
            GiveTextures();
            _log.emplace();
        }

        void TearDown() override {
            _log.reset();
            DemoSceneFixture::TearDown();
            CoreManager::GetCommandLine().Set({_arguments.data(), _arguments.size()});
        }

        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
            Draw();
        }

        /// What the DemoShapeComponent of @p node draws, in scene units (the view of the scene is the output)
        const BECore::Tests::DrawCall& DrawShape(SceneNode& node) {
            _renderer->ClearCalls();
            Require(node.GetComponent<DemoShapeComponent>()).OnDraw();
            EXPECT_EQ(_renderer->calls.size(), 1u);
            return _renderer->calls.front();
        }

        void ExpectNothingLogged() {
            LogEvent::Flush();
            for (const LogLevel level : {LogLevel::Warning, LogLevel::Error}) {
                const Vector<String> messages = Require(_log).Messages(level, {});
                EXPECT_TRUE(messages.empty()) << messages.front().c_str();
            }
        }

        Vector<String> _arguments;
        Optional<BECore::Tests::LogRecorder> _log;
    };

    // A body or a shape that the physics refuses is logged, so a clean log says the content is taken whole
    TEST_F(DemoPhysicsTest, TheWorldRunsTheSceneWithoutAProblem) {
        const float before = Component<TransformComponent>("Windmill").GetRotation().z;

        Run(3 * kSecond);

        const PhysicsWorld2D* const world = GetScene().FindSystem<PhysicsWorld2D>();
        ASSERT_NE(world, nullptr);
        EXPECT_TRUE(world->IsBuilt());
        EXPECT_NE(Component<TransformComponent>("Windmill").GetRotation().z, before);
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysicsTest, EveryColliderShapeIsInTheScene) {
        const SceneNode& root = GetScene().GetRootNode();

        EXPECT_TRUE(HasBelow<BoxColliderComponent>(root));
        EXPECT_TRUE(HasBelow<SphereColliderComponent>(root));
        EXPECT_TRUE(HasBelow<CapsuleColliderComponent>(root));
        EXPECT_TRUE(HasBelow<Polygon2DColliderComponent>(root));
        EXPECT_TRUE(HasBelow<Chain2DColliderComponent>(root));
    }

    TEST_F(DemoPhysicsTest, TheShapeOfATurnedNodeIsDrawnWhereItStands) {
        // The node `Capsule`: 150 by 28 about (250, 480), turned 14 degrees, its right end up
        const Vec2 centre(250.0f, 480.0f);
        constexpr float kRadius = 14.0f;
        constexpr float kHalfLength = 75.0f;
        const float turn = -14.0f * std::numbers::pi_v<float> / 180.0f;
        const Vec2 along(std::cos(turn), std::sin(turn));

        const BECore::Tests::DrawCall& call = DrawShape(Node("Capsule"));

        ASSERT_EQ(call.kind, DrawKind::Geometry);
        float ahead = 0.0f;
        float behind = 0.0f;
        for (const GeometryVertex& vertex : call.vertices) {
            const Vec2 point(vertex.x, vertex.y);
            EXPECT_NEAR(DistanceToSegment(point, centre - along * (kHalfLength - kRadius), centre + along * (kHalfLength - kRadius)), kRadius, kTolerance);
            const float reach = (point.x - centre.x) * along.x + (point.y - centre.y) * along.y;
            ahead = eastl::max(ahead, reach);
            behind = eastl::min(behind, reach);
        }
        EXPECT_NEAR(ahead, kHalfLength, kTolerance);
        EXPECT_NEAR(behind, -kHalfLength, kTolerance);
    }

    TEST_F(DemoPhysicsTest, APolygonIsDrawnAsTheHullOfItsPoints) {
        // A square of side 40 with its corners out of order and a point inside, about (100, 100)
        const auto loader = [](StringView, pugi::xml_document& out, String&) {
            return static_cast<bool>(out.load_string(
                R"(<node name="Probe"><components><component type="TransformComponent" x="100" y="100"/><component type="Polygon2DColliderComponent"><points><item x="20" y="20"/><item x="-20" y="-20"/><item x="0" y="5"/><item x="20" y="-20"/><item x="-20" y="20"/></points></component><component type="DemoShapeComponent"/></components></node>)"));
        };
        pugi::xml_document reference;
        reference.append_child("node").append_attribute("ref").set_value("nodes/Probe");
        const IntrusivePtr<SceneNode> probe = GetScene().InstantiateNode(reference.document_element(), loader);
        ASSERT_TRUE(probe);

        const BECore::Tests::DrawCall& call = DrawShape(*probe);

        ASSERT_EQ(call.vertices.size(), 4u);
        for (const GeometryVertex& vertex : call.vertices) {
            EXPECT_EQ(std::abs(vertex.x - 100.0f), 20.0f);
            EXPECT_EQ(std::abs(vertex.y - 100.0f), 20.0f);
        }
        float area = 0.0f;
        for (size_t i = 0; i + 2 < call.indices.size(); i += 3) {
            const GeometryVertex& a = call.vertices[call.indices[i]];
            const GeometryVertex& b = call.vertices[call.indices[i + 1]];
            const GeometryVertex& c = call.vertices[call.indices[i + 2]];
            area += std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * 0.5f;
        }
        EXPECT_EQ(area, 1600.0f);
    }

}  // namespace BECore::Demo::Tests
