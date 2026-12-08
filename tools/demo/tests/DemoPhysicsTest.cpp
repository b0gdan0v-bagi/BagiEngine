// The physics scene of `BagiDemo --physics` (config/SceneConfig.xml, config/nodes/DemoBall.xml, Components/): the shipped content under fixed steps,
// the balls poured by the pointer and by the panel, the joints, the determinism reference (data/DemoPhysicsReference.txt) and what the demo draws of
// the physics the engine has no renderer for. The demo's configs are not mounted in the test environment: the node file and the words are read from the
// source folder.

#include <BECore/Application/CommandLine.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UIStrings.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <Demo/Components/DemoPhysicsFieldComponent.h>
#include <Demo/Components/DemoShapeComponent.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/Chain2DColliderComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <Physics/Components/RevoluteJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsWorld2D.h>
#include <bit>
#include <cmath>
#include <numbers>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    using BECore::Tests::DrawKind;
    using BECore::Tests::Require;

    namespace {

        constexpr int kSecond = 32;  // frames of kFrame
        constexpr float kTolerance = 0.01f;
        constexpr const char* kField = "PhysicsField";
        constexpr const char* kPanel = "PhysicsPanel";
        constexpr const char* kPortion = "PhysicsPortion";
        constexpr Rect kInsideWalls{40.0f, 80.0f, 900.0f, 616.0f};
        // The solver is soft: a joint under the swing gives this much at most, in scene units
        constexpr float kJointGive = 1.0f;
        // A ball falls this far at most in the frame that drops it
        constexpr float kFirstFall = 2.0f;

        constexpr int kDeterminismSteps = 600;
        /// What a miss of the reference prints ahead of the lines of the run
        constexpr const char* kMissAdvice = "The numbers differ from tools/demo/tests/data/DemoPhysicsReference.txt. Unless the scene was changed on purpose, a build or a piece of math "
                                            "changed (a fused multiply-add, a libm call, the order of creation, Box2D's SIMD choice) until shown otherwise: a miss is no reason to update "
                                            "the file until the cause is known. The lines of this run:";

        template <typename T>
        bool HasBelow(const SceneNode& node) {
            if (node.GetComponent<T>()) {
                return true;
            }
            return eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [](const auto& child) { return HasBelow<T>(*child); });
        }

        float Distance(Vec2 a, Vec2 b) {
            const Vec2 way = b - a;
            return std::sqrt(way.x * way.x + way.y * way.y);
        }

        /// The point @p fromCentre of the box of @p node, in scene units: where an anchor of a joint is, and with nothing the centre
        Vec2 PointOf(const SceneNode& node, Vec3 fromCentre = {}) {
            const Optional<NodeBox> box = FindNodeBox(node);
            EXPECT_TRUE(box) << node.GetName().CStr();
            return box ? box->GetBoxToScene().TransformPoint(box->GetSize() * 0.5f + Vec2(fromCentre.x, fromCentre.y)) : Vec2();
        }

        /// The bits of the position and of the turn about Z of every body that can move, a line per body in tree order
        void AppendBodies(const SceneNode& node, String& lines) {
            if (const auto body = node.GetComponent<RigidBodyComponent>(); body && body->GetBodyType() != RigidBodyType::Static) {
                const TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
                const Vec2 position = transform.GetPosition2D();
                const Quat& rotation = transform.GetRotation();
                lines += Format("{} {:08x} {:08x} {:08x} {:08x}\n", node.GetName().CStr(), std::bit_cast<uint32_t>(position.x), std::bit_cast<uint32_t>(position.y),
                                std::bit_cast<uint32_t>(rotation.z), std::bit_cast<uint32_t>(rotation.w));
            }
            for (const auto& child : node.GetChildren()) {
                AppendBodies(*child, lines);
            }
        }

        /// The lines of the file @p path without its comments
        String ReferenceLines(const Path& path) {
            const String text = BECore::Tests::ReadFile(path);
            String lines;
            StringView rest = text;
            while (!rest.empty()) {
                const size_t end = rest.find('\n');
                const StringView line = rest.substr(0, end);
                rest.remove_prefix(end == StringView::npos ? rest.size() : end + 1);
                if (!line.empty() && line.front() != '#') {
                    lines.append(line.data(), line.size());
                    lines.push_back('\n');
                }
            }
            return lines;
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

            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());

            ASSERT_NO_FATAL_FAILURE(LoadScene());
            ASSERT_EQ(GetScene().GetName(), DemoPhysicsNames::scene);
            GiveTextures();
            _field = Node(kField).GetComponent<DemoPhysicsFieldComponent>();
            ASSERT_TRUE(_field);
            _field->UseNodeLoader(MakeDirectoryNodeLoader(DemoRoot() / "config"));
            _log.emplace();
        }

        void TearDown() override {
            _log.reset();
            _field.Reset();
            DemoSceneFixture::TearDown();
            CoreManager::GetUIStrings().Clear();
            CoreManager::GetCommandLine().Set({_arguments.data(), _arguments.size()});
        }

        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
            Draw();
        }

        /// One portion by the button, then kDeterminismSteps updates of one fixed step each
        String RunToTheReference() {
            ClickOn(Component<UICanvasComponent>(kPanel), kPortion);
            Time& time = CoreManager::GetTime();
            for (int i = 0; i < kDeterminismSteps; ++i) {
                time.Advance(time.GetFixedDeltaTime());
                _manager->UpdateAll();
            }
            const PhysicsWorld2D* const world = GetScene().FindSystem<PhysicsWorld2D>();
            EXPECT_EQ(world ? world->GetStepCount() : 0u, static_cast<uint64_t>(kDeterminismSteps));
            String lines;
            AppendBodies(GetScene().GetRootNode(), lines);
            return lines;
        }

        /// A left click on the scene at @p point, after a draw so that the order of the pointer targets is current
        void PressField(Vec2 point) {
            Draw();
            BECore::Tests::PressLeftAt(point.x, point.y);
            CoreManager::GetUIInput().DispatchMouseButtonUp(BECore::Tests::Button(point.x, point.y, false));
        }

        void PressPortion() {
            ClickOn(Component<UICanvasComponent>(kPanel), kPortion);
        }

        /// The balls in the field, the oldest first
        const SceneNode::ChildList& Balls() const {
            return Node(kField).GetChildren();
        }

        /// What the DemoShapeComponent of @p node draws, in scene units (the view of the scene is the output)
        const BECore::Tests::DrawCall& DrawShape(SceneNode& node) {
            _renderer->ClearCalls();
            Require(node.GetComponent<DemoShapeComponent>()).OnDraw();
            EXPECT_EQ(_renderer->calls.size(), 1u);
            return BECore::Tests::At(_renderer->calls, 0);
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
        IntrusivePtr<DemoPhysicsFieldComponent> _field;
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

    TEST_F(DemoPhysicsTest, ThePendulumSwingsOnItsRodAndTheChainStaysTogether) {
        const SceneNode& anchor = Node("PendulumAnchor");
        const SceneNode& bob = Node("PendulumBob");
        const float rod = Distance(PointOf(anchor), PointOf(bob));
        const SceneNode::ChildList& chain = Node("HangingChain").GetChildren();
        ASSERT_GT(chain.size(), 1u);
        const Vec2 chainEnd = PointOf(*chain.back());
        float farthest = PointOf(bob).x;

        for (int i = 0; i < 10 * kSecond; ++i) {
            Update();
            farthest = eastl::max(farthest, PointOf(bob).x);
            ASSERT_NEAR(Distance(PointOf(anchor), PointOf(bob)), rod, kJointGive) << "frame " << i;
            // The first node is the anchor; each link after it holds the joint to the one before
            for (size_t link = 1; link < chain.size(); ++link) {
                const auto joint = chain[link]->GetComponent<RevoluteJointComponent>();
                ASSERT_TRUE(joint);
                ASSERT_NEAR(Distance(PointOf(*chain[link - 1], joint->GetAnchorA()), PointOf(*chain[link], joint->GetAnchorB())), 0.0f, kJointGive) << "link " << link << ", frame " << i;
            }
        }

        EXPECT_GT(farthest, PointOf(anchor).x) << "the bob did not swing over to the other side";
        EXPECT_GT(Distance(PointOf(*chain.back()), chainEnd), rod * 0.1f) << "the chain did not move";
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysicsTest, TheRodRunsFromOneAnchorOfTheJointToTheOther) {
        Run(kSecond / 2);
        const Vec2 from = PointOf(Node("PendulumAnchor"));
        const Vec2 to = PointOf(Node("PendulumBob"));

        const BECore::Tests::DrawCall& call = DrawShape(Node("PendulumBob"));

        ASSERT_EQ(call.vertices.size(), 4u);
        const auto middle = [&call](size_t a, size_t b) { return Vec2((call.vertices[a].x + call.vertices[b].x) * 0.5f, (call.vertices[a].y + call.vertices[b].y) * 0.5f); };
        EXPECT_NEAR(Distance(middle(0, 3), from), 0.0f, kTolerance);
        EXPECT_NEAR(Distance(middle(1, 2), to), 0.0f, kTolerance);
    }

    TEST_F(DemoPhysicsTest, APourAndSixHundredStepsGiveTheReference) {
        const Path file = DemoRoot() / "tests" / "data" / "DemoPhysicsReference.txt";
        const String first = RunToTheReference();

        EXPECT_EQ(first, ReferenceLines(file)) << kMissAdvice << "\n" << first.c_str();

        TearDown();
        ASSERT_NO_FATAL_FAILURE(SetUp());
        EXPECT_EQ(RunToTheReference(), first) << "a second run of the scene differs from the first";
    }

    TEST_F(DemoPhysicsTest, APressOnTheFieldPoursThereStartingUnderThePointer) {
        PressField({300.7f, 150.4f});

        Update();

        ASSERT_EQ(Balls().size(), 1u);
        const SceneNode& ball = *Balls().front();
        const Vec2 centre = PointOf(ball);
        EXPECT_EQ(centre.x, 300.0f);
        EXPECT_NEAR(centre.y, 150.0f, kFirstFall);
        const auto sprite = ball.GetComponent<SpriteRendererComponent>();
        ASSERT_TRUE(sprite);
        EXPECT_NE(CoreManager::GetTextureLibrary().GetSprite(sprite->_spriteId), nullptr);
    }

    TEST_F(DemoPhysicsTest, TheButtonPoursOnePortion) {
        ASSERT_NO_FATAL_FAILURE(PressPortion());

        Run(5 * kSecond);

        EXPECT_EQ(Balls().size(), static_cast<size_t>(_field->_portion));
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysicsTest, PastTheCapTheOldestBallsGo) {
        _field->_portion = 5;
        _field->_maxBalls = 8;
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Run(kSecond);
        ASSERT_EQ(Balls().size(), 5u);
        const IntrusivePtr<SceneNode> first = Balls().front();

        ASSERT_NO_FATAL_FAILURE(PressPortion());
        Run(kSecond);

        EXPECT_EQ(Balls().size(), 8u);
        EXPECT_EQ(first->TryGetScene(), nullptr);
    }

    // A full field, poured against the walls as well as by the button: none is squeezed out by the pile or the windmill
    TEST_F(DemoPhysicsTest, AFullFieldSettlesInsideTheWalls) {
        const Vec2 corners[] = {{41.0f, 81.0f}, {939.0f, 81.0f}, {41.0f, 695.0f}, {939.0f, 695.0f}, {490.0f, 600.0f}};
        for (const Vec2 corner : corners) {
            PressField(corner);
            Run(2 * kSecond);
        }
        while (Balls().size() < static_cast<size_t>(_field->_maxBalls)) {
            ASSERT_NO_FATAL_FAILURE(PressPortion());
            Run(2 * kSecond);
        }

        Run(10 * kSecond);

        ASSERT_EQ(Balls().size(), static_cast<size_t>(_field->_maxBalls));
        for (const auto& ball : Balls()) {
            const Vec2 centre = PointOf(*ball);
            EXPECT_TRUE(centre.x > kInsideWalls.x && centre.x < kInsideWalls.x + kInsideWalls.w) << centre.x << ", " << centre.y;
            EXPECT_TRUE(centre.y > kInsideWalls.y && centre.y < kInsideWalls.y + kInsideWalls.h) << centre.x << ", " << centre.y;
        }
        ExpectNothingLogged();
    }

    TEST_F(DemoPhysicsTest, ASteadyFrameAfterAPourAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(PressPortion());
        // As the application runs frames: the frame arena ends with each, or the draws would fill it chunk by chunk
        const auto frames = [this](int count) {
            for (int i = 0; i < count; ++i) {
                Update();
                Draw();
                FrameArena::Advance();
            }
        };
        // Long enough that the balls lie still and no list of the physics grows any more
        frames(15 * kSecond);

        BECore::Tests::ExpectNoAllocations([&] { frames(2 * kSecond); });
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
