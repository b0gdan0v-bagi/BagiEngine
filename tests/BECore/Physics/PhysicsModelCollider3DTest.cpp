// The convex hull and the mesh of a model in a 3D physics world: where they stand, what they meet, when they are made anew and what they refuse.

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
// clang-format on
#include <BECore/Model/ModelHotReload.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Common/Printers.h>
#include <Physics/Components/ConvexHullColliderComponent.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kRest = 0.05f;  // how far a resting shape may sit from where its sides touch, in metres: Jolt lets shapes overlap by its slop
        constexpr float kBounds = 1.0e-3f;
        constexpr int kSettle3D = 5 * kStepsPerSecond;

        /// A node at (0, @p y, 0) with the components @p components
        String Placed(StringView name, float y, StringView components, StringView transform = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" y="{}" {}/>{}</components></node>)", name, y, transform, components);
        }

        /// The shape element of the class @p type that takes the model @p model, with the attributes @p attributes
        String ModelCollider(StringView type, StringView model, StringView attributes = {}) {
            return Format(R"(<component type="{}" {} {}/>)", type, model.empty() ? String() : Format(R"(model="{}")", model), attributes);
        }

        class PhysicsModelCollider3DTest : public PhysicsModelScene3DTest {
        protected:
            /// Writes @p bytes over the model @p name and takes the file in as the editor does; false when it is refused
            bool Reload(const char* name, const String& bytes) const {
                WriteModel(name, bytes);
                return CoreManager::GetModelHotReload().Reload(PoolString::Intern(ModelFile(name))).has_value();
            }

            /// Whether a pick straight down at @p x meets the shape of the hull of @p node where its node is now
            bool IsPickedAt(StringView node, float x) const {
                const Ray3 down{{x, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}};
                const Optional<ScenePickShape> picked = Physics3D().FindPickShape(Component<ConvexHullColliderComponent>(node), down, 10.0f);
                return picked && picked->enter;
            }

            Vec3 Position3D(StringView node) const {
                return Require(Node(node).FindTransform()).GetPosition();
            }

            template <typename T>
            const PhysicsColliderRecord3D& RecordOf(StringView node) const {
                return Physics3D().GetState().colliders.Get(Component<T>(node));
            }

            const PhysicsBodyRecord3D& BodyOf(StringView node) const {
                return Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>(node));
            }

            void ExpectBounds(const JPH::Shape& shape, JPH::Vec3 low, JPH::Vec3 high) const {
                // In the space of the body, as the shape sits in it
                const JPH::AABox bounds = shape.GetWorldSpaceBounds(JPH::Mat44::sTranslation(shape.GetCenterOfMass()), JPH::Vec3::sReplicate(1.0f));
                EXPECT_NEAR(bounds.mMin.GetX(), low.GetX(), kBounds);
                EXPECT_NEAR(bounds.mMin.GetY(), low.GetY(), kBounds);
                EXPECT_NEAR(bounds.mMin.GetZ(), low.GetZ(), kBounds);
                EXPECT_NEAR(bounds.mMax.GetX(), high.GetX(), kBounds);
                EXPECT_NEAR(bounds.mMax.GetY(), high.GetY(), kBounds);
                EXPECT_NEAR(bounds.mMax.GetZ(), high.GetZ(), kBounds);
            }

            void WriteField(IComponent& component, StringView field, const String& value) const {
                ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, PropertyValue(value), {.allowInterning = true}).has_value());
                component.OnPropertyWritten(field);
            }

            String Hull(StringView name, float y, StringView model, StringView body = {}) const {
                return Placed(name, y, Format(R"(<component type="RigidBodyComponent" {}/>{})", body, ModelCollider("ConvexHullColliderComponent", model)));
            }

            String Ground(StringView name, StringView model, StringView body = R"(bodyType="Static")", StringView attributes = {}) const {
                return Placed(name, 0.0f, Format(R"(<component type="RigidBodyComponent" {}/>{})", body, ModelCollider("MeshColliderComponent", model, attributes)));
            }
        };

    }  // namespace

    TEST_F(PhysicsModelCollider3DTest, ADynamicHullFallsOnAFloorAndRestsOnIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), Hull("Hull", 3.0f, ModelFile("box.glb")))));
        Step(kSettle3D);

        EXPECT_NEAR(Position3D("Hull").y, 0.5f, kRest);
        EXPECT_NEAR(Position3D("Hull").x, 0.0f, kRest);
        EXPECT_FALSE(BodyOf("Hull").body.IsInvalid());
        ASSERT_TRUE(RecordOf<ConvexHullColliderComponent>("Hull").shape != nullptr);
        EXPECT_FALSE(BodyOf("Hull").massless) << "a hull has a density, so its body has a mass";
    }

    TEST_F(PhysicsModelCollider3DTest, ABallFallsOnAMeshFloorAndRestsOnIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb")), ContactBall3D("Ball", 2.0f, 3.0f))));
        Step(kSettle3D);

        EXPECT_NEAR(Position3D("Ball").y, 0.5f, kRest);
        EXPECT_NEAR(Position3D("Ball").x, 2.0f, kRest);
    }

    TEST_F(PhysicsModelCollider3DTest, AMeshHoldsOnlyFromTheSideItsTrianglesFace) {
        // Jolt's contacts ignore a triangle seen from behind: a ball thrown up at the floor from below, whose triangles face up, passes through
        constexpr StringView kBelow = R"(<node name="Below"><components><component type="TransformComponent" x="5" y="-3.03"/><component type="RigidBodyComponent" gravityScale="0">
            <linearVelocity x="0" y="6" z="0"/></component><component type="SphereColliderComponent" radius="0.5"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb")), kBelow)));
        Step(2 * kStepsPerSecond);
        EXPECT_GT(Position3D("Below").y, 2.0f);
    }

    TEST_F(PhysicsModelCollider3DTest, TheModelOfTheRendererOfTheNodeIsTheOneAColliderWithoutItsOwnTakes) {
        const String renderer = Format(R"(<component type="ModelRendererComponent" model="{}"/>)", ModelFile("box.glb"));
        const String body = Placed("Hull", 3.0f, Format(R"(<component type="RigidBodyComponent"/>{}{})", renderer, ModelCollider("ConvexHullColliderComponent", {})));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), body)));
        Step(kSettle3D);
        EXPECT_NEAR(Position3D("Hull").y, 0.5f, kRest);

        // Its own model wins over the renderer's
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}", kWorld3D, ContactFloor3D(),
                        Placed("Hull", 3.0f, Format(R"(<component type="RigidBodyComponent"/>{}{})", renderer, ModelCollider("ConvexHullColliderComponent", ModelFile("big.glb")))))));
        Step(kSettle3D);
        EXPECT_NEAR(Position3D("Hull").y, 1.0f, kRest);
    }

    TEST_F(PhysicsModelCollider3DTest, TheScaleAndTheOffsetOfTheNodesMoveTheShapeAsTheyDoABox) {
        // The part is 2 times the body, 1 along x from it, and its cube of 1 m is moved 1 along y before that: it covers x 0..2, y 1..3, z -1..1
        const String part = Placed("Part", 0.0f, Format(R"(<component type="ConvexHullColliderComponent" model="{}"><offset x="0" y="1" z="0"/></component>)", ModelFile("box.glb")),
                                   R"(x="1" scaleX="2" scaleY="2" scaleZ="2")");
        const String body =
            Format(R"(<node name="Body"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/></components><children>{}</children></node>)", part);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, body)));
        Step();

        const PhysicsColliderRecord3D& record = RecordOf<ConvexHullColliderComponent>("Part");
        ASSERT_TRUE(record.shape != nullptr);
        ExpectBounds(*record.shape, JPH::Vec3(0.0f, 1.0f, -1.0f), JPH::Vec3(2.0f, 3.0f, 1.0f));
    }

    TEST_F(PhysicsModelCollider3DTest, AHullOnAKinematicBodyIsCarriedAndPushesAndAMeshOnOneHoldsABall) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(
            "{}{}{}{}", kWorld3D, ContactFloor3D(),
            Placed("Pusher", 0.5f,
                   R"(<component type="RigidBodyComponent" bodyType="Kinematic"><linearVelocity x="2" y="0" z="0"/></component>)" + ModelCollider("ConvexHullColliderComponent", ModelFile("box.glb")),
                   R"(x="-3")"),
            ContactBall3D("Ball", 2.0f, 0.5f))));
        Step(4 * kStepsPerSecond);
        EXPECT_NEAR(Position3D("Pusher").x, 5.0f, 0.1f);
        EXPECT_GT(Position3D("Ball").x, 3.5f) << "the ball is pushed ahead of the hull";

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb"), R"(bodyType="Kinematic")"), ContactBall3D("Ball", 0.0f, 3.0f))));
        Step(kSettle3D);
        EXPECT_NEAR(Position3D("Ball").y, 0.5f, kRest);
        EXPECT_FALSE(BodyOf("Ground").body.IsInvalid());
    }

    TEST_F(PhysicsModelCollider3DTest, AMeshOnADynamicBodyMakesNoShapeAndNoBodyUntilTheBodyIsStatic) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb"), {}))));
        Step();
        EXPECT_TRUE(RecordOf<MeshColliderComponent>("Ground").shape == nullptr);
        EXPECT_TRUE(BodyOf("Ground").body.IsInvalid());
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Ground", "", "has no mass, so a dynamic body cannot take it"), 1u);

        RigidBodyComponent& body = Component<RigidBodyComponent>("Ground");
        ASSERT_NO_FATAL_FAILURE(WriteField(body, "bodyType", String("Static")));
        Step();
        EXPECT_TRUE(RecordOf<MeshColliderComponent>("Ground").shape != nullptr);
        EXPECT_FALSE(BodyOf("Ground").body.IsInvalid());
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Ground", "", "has no mass"), 0u);

        ASSERT_NO_FATAL_FAILURE(WriteField(body, "bodyType", String("Dynamic")));
        Step();
        EXPECT_TRUE(RecordOf<MeshColliderComponent>("Ground").shape == nullptr);
    }

    TEST_F(PhysicsModelCollider3DTest, AWriteOfTheModelOfTheColliderOrOfItsRendererMakesTheShapeAnew) {
        const String renderer = Format(R"(<component type="ModelRendererComponent" model="{}"/>)", ModelFile("box.glb"));
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}{}", kWorld3D, Placed("Followed", 0.0f, Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{}{})", renderer, ModelCollider("ConvexHullColliderComponent", {}))),
                   Placed("Own", 0.0f, Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{})", ModelCollider("ConvexHullColliderComponent", ModelFile("box.glb")))))));
        Step();
        const JPH::Shape* const followed = RecordOf<ConvexHullColliderComponent>("Followed").shape.GetPtr();
        const JPH::Shape* const own = RecordOf<ConvexHullColliderComponent>("Own").shape.GetPtr();
        ASSERT_TRUE(followed != nullptr && own != nullptr);
        ExpectBounds(*followed, JPH::Vec3(-0.5f, -0.5f, -0.5f), JPH::Vec3(0.5f, 0.5f, 0.5f));

        Step();
        EXPECT_EQ(RecordOf<ConvexHullColliderComponent>("Followed").shape.GetPtr(), followed) << "nothing was written";

        ModelRendererComponent& shown = Component<ModelRendererComponent>("Followed");
        shown._model = PoolString::Intern(ModelFile("big.glb"));
        shown.ReloadModel();
        Step();
        ASSERT_TRUE(RecordOf<ConvexHullColliderComponent>("Followed").shape != nullptr);
        ExpectBounds(*RecordOf<ConvexHullColliderComponent>("Followed").shape, JPH::Vec3(-1.0f, -1.0f, -1.0f), JPH::Vec3(1.0f, 1.0f, 1.0f));
        EXPECT_EQ(RecordOf<ConvexHullColliderComponent>("Own").shape.GetPtr(), own) << "the renderer of another node is no concern of it";

        ASSERT_NO_FATAL_FAILURE(WriteField(Component<ConvexHullColliderComponent>("Own"), "model", ModelFile("big.glb")));
        Step();
        ExpectBounds(*RecordOf<ConvexHullColliderComponent>("Own").shape, JPH::Vec3(-1.0f, -1.0f, -1.0f), JPH::Vec3(1.0f, 1.0f, 1.0f));
    }

    TEST_F(PhysicsModelCollider3DTest, AReloadedModelRemakesTheShapesOfItsCollidersAndARefusedFileKeepsThem) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(
            "{}{}{}", kWorld3D, Placed("Hull", 0.0f, Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{})", ModelCollider("ConvexHullColliderComponent", ModelFile("box.glb")))),
            Ground("Mesh", ModelFile("box.glb")))));
        Step();
        ExpectBounds(*RecordOf<ConvexHullColliderComponent>("Hull").shape, JPH::Vec3(-0.5f, -0.5f, -0.5f), JPH::Vec3(0.5f, 0.5f, 0.5f));

        ASSERT_TRUE(Reload("box.glb", CubeGlb(2.0f)));
        Step();
        ExpectBounds(*RecordOf<ConvexHullColliderComponent>("Hull").shape, JPH::Vec3(-1.0f, -1.0f, -1.0f), JPH::Vec3(1.0f, 1.0f, 1.0f));
        ExpectBounds(*RecordOf<MeshColliderComponent>("Mesh").shape, JPH::Vec3(-1.0f, -1.0f, -1.0f), JPH::Vec3(1.0f, 1.0f, 1.0f));

        const JPH::Shape* const kept = RecordOf<ConvexHullColliderComponent>("Hull").shape.GetPtr();
        EXPECT_FALSE(Reload("box.glb", "not a model"));
        Step();
        EXPECT_EQ(RecordOf<ConvexHullColliderComponent>("Hull").shape.GetPtr(), kept);
    }

    TEST_F(PhysicsModelCollider3DTest, ThePreviewShapeWithoutAWorldFollowsAReloadAlsoOfAModelThatHadFailed) {
        WriteModel("late.glb", "not a model");
        const auto hull = [](StringView name, StringView model) {
            return Placed(name, 0.0f, Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{})", ModelCollider("ConvexHullColliderComponent", model)));
        };
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, hull("Hull", ModelFile("box.glb")), hull("Late", ModelFile("late.glb")))));
        ASSERT_TRUE(IsPickedAt("Hull", 0.25f));
        ASSERT_FALSE(IsPickedAt("Hull", 0.75f));
        ASSERT_FALSE(IsPickedAt("Late", 0.25f));

        ASSERT_TRUE(Reload("box.glb", CubeGlb(2.0f)));
        ASSERT_TRUE(Reload("late.glb", CubeGlb(1.0f)));

        EXPECT_TRUE(IsPickedAt("Hull", 0.75f));
        EXPECT_TRUE(IsPickedAt("Late", 0.25f));
        EXPECT_FALSE(Physics3D().IsBuilt());
    }

    TEST_F(PhysicsModelCollider3DTest, LayersAndMasksHoldForAHullAndAMeshAsForAnyShape) {
        // Only the ball that meets the layer of the ground rests on it; the other falls through the mesh and the hull alike
        const auto ball = [](StringView name, float x, StringView meets) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="3"/><component type="RigidBodyComponent"/>
                <component type="SphereColliderComponent" radius="0.5"><collisionMask><item value="{}"/></collisionMask></component></components></node>)",
                          name, x, meets);
        };
        ASSERT_NO_FATAL_FAILURE(Load(Format(
            "{}{}{}{}{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb"), R"(bodyType="Static")", R"(collisionLayer="Ground")"), ball("Meets", -3.0f, "Ground"), ball("Misses", 3.0f, "Other"),
            Placed("Block", 1.0f,
                   Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{})", ModelCollider("ConvexHullColliderComponent", ModelFile("big.glb"), R"(collisionLayer="Block")")),
                   R"(x="8")"),
            ball("Passes", 8.0f, "Other"))));
        Step(kSettle3D);

        EXPECT_NEAR(Position3D("Meets").y, 0.5f, kRest);
        EXPECT_LT(Position3D("Misses").y, -3.0f);
        EXPECT_LT(Position3D("Passes").y, -3.0f);
    }

    TEST_F(PhysicsModelCollider3DTest, ABallRollingAcrossTheSeamOfTwoTrianglesEndsAndBeginsATouchWithTheOneColliderAndNamesIt) {
        // The floor is two triangles that share the diagonal x = z. The key of a touch holds the sub shape id, so the touch of a mesh is per
        // triangle, as a 2D chain's is per segment: a ball that rolls over the seam ends one touch and begins another with the same collider
        constexpr StringView kRoller = R"(<node name="Ball"><components><component type="TransformComponent" x="-3" y="0.5"/><component type="RigidBodyComponent">
            <linearVelocity x="2" y="0" z="0"/></component><component type="SphereColliderComponent" radius="0.5"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb")), kRoller)));
        size_t begun = 0;
        size_t ended = 0;
        for (int i = 0; i < 3 * kStepsPerSecond; ++i) {
            Step();
            for (const PhysicsContactKind kind : {PhysicsContactKind::BeginTouch, PhysicsContactKind::EndTouch}) {
                for (const PhysicsContact& contact : Contacts(kind)) {
                    const PhysicsContactSide& ground = NameOf(contact.a) == "Ground" ? contact.a : contact.b;
                    EXPECT_EQ(ground.collider.Get(), &Component<MeshColliderComponent>("Ground"));
                    (kind == PhysicsContactKind::BeginTouch ? begun : ended) += 1;
                }
            }
        }
        EXPECT_GT(Position3D("Ball").x, 0.5f) << "the ball crossed the seam";
        EXPECT_NEAR(Position3D("Ball").y, 0.5f, kRest) << "and never left the floor";
        EXPECT_GE(ended, 1u) << "a collapsed touch would have no end while the ball stays on the floor";
        EXPECT_EQ(begun, ended + 1) << "the ball still touches a triangle";
    }

    TEST_F(PhysicsModelCollider3DTest, AHullSensorSeesABallEnterAndLeave) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(
            "{}{}{}{}", kWorld3D, ContactFloor3D(),
            Placed("Zone", 3.0f, Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{})", ModelCollider("ConvexHullColliderComponent", ModelFile("big.glb"), R"(sensor="true")"))),
            ContactBall3D("Ball", 0.0f, 6.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin));
        Only(PhysicsContactKind::SensorBegin, "Zone", "Ball");
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorEnd));
        Only(PhysicsContactKind::SensorEnd, "Zone", "Ball");
    }

    TEST_F(PhysicsModelCollider3DTest, TheSameModelOfTenCollidersIsCookedOnceAndItsEntryGoesWhenNoColliderAsksAgain) {
        String nodes;
        for (int i = 0; i < 10; ++i) {
            nodes += Placed(Format("Crate{}", i), 2.0f * static_cast<float>(i),
                            Format(R"(<component type="RigidBodyComponent" bodyType="Static"/>{})", ModelCollider("ConvexHullColliderComponent", ModelFile("box.glb"))));
        }
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, nodes)));
        Step();
        EXPECT_EQ(CookCount(), 1u);
        EXPECT_EQ(Physics3D().GetState().modelShapes.GetEntryCount(), 1u);
        for (int i = 1; i < 10; ++i) {
            EXPECT_NE(RecordOf<ConvexHullColliderComponent>(Format("Crate{}", i)).shape.GetPtr(), RecordOf<ConvexHullColliderComponent>("Crate0").shape.GetPtr())
                << "each collider has a shape of its own: its user data is its own tag";
        }

        Step();
        EXPECT_EQ(CookCount(), 1u);
        EXPECT_EQ(Physics3D().GetState().modelShapes.GetEntryCount(), 0u) << "nobody asked in that step";
    }

    TEST_F(PhysicsModelCollider3DTest, ARemovedColliderTakesItsShapeAway) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Ground("Ground", ModelFile("floor.glb")))));
        Step();
        ASSERT_TRUE(RecordOf<MeshColliderComponent>("Ground").shape != nullptr);
        EXPECT_FALSE(BodyOf("Ground").shapes.empty());

        Node("Ground").RemoveComponent("MeshColliderComponent"_intern);
        Step(2);
        EXPECT_TRUE(BodyOf("Ground").shapes.empty());
        EXPECT_EQ(Physics3D().GetState().modelShapes.GetEntryCount(), 0u);
    }

    TEST_F(PhysicsModelCollider3DTest, AModelThatDoesNotLoadMakesNoShapeAndOneFindingAndIsNotAskedForAgain) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Hull("Lost", 0.0f, ModelFile("missing.glb"), R"(bodyType="Static")"), Hull("Bare", 0.0f, {}, R"(bodyType="Static")"))));
        Step(3);

        EXPECT_TRUE(RecordOf<ConvexHullColliderComponent>("Lost").shape == nullptr);
        EXPECT_TRUE(RecordOf<ConvexHullColliderComponent>("Bare").shape == nullptr);
        EXPECT_EQ(CookCount(), 0u);
        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Lost", "model", "does not load"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Bare", "model", "is empty"), 1u);

        // The file appears and the collider is written: the shape is made then
        WriteModel("missing.glb", CubeGlb(1.0f));
        CoreManager::GetResourceManager().ClearCache();
        ASSERT_NO_FATAL_FAILURE(WriteField(Component<ConvexHullColliderComponent>("Lost"), "model", ModelFile("missing.glb")));
        Step();
        EXPECT_TRUE(RecordOf<ConvexHullColliderComponent>("Lost").shape != nullptr);
    }

}  // namespace BECore::Tests
