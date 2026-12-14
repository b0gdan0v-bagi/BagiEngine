// What content_validate says about the physics components of a scene that a 3D world simulates: each finding once, and none from the 2D rules.

#include <BECore/Config/ContentVersion.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <EASTL/sort.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr StringView kBox = R"(<component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component>)";
        constexpr StringView kSphere3D = R"(<component type="SphereColliderComponent" radius="0.5"/>)";

        /// A node named @p name with the transform attributes @p transform, the components @p components and the nodes @p children
        String Node3D(StringView name, StringView transform, StringView components, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" {}/>{}</components><children>{}</children></node>)", name, transform, components, children);
        }

        class PhysicsFinding3DTest : public PhysicsScene3DTest {};

        class PhysicsModelFinding3DTest : public PhysicsModelScene3DTest {
        protected:
            /// A node of a static body with the shape @p type that takes @p model, with the attributes @p attributes of the shape and @p body of the body
            static String Shaped(StringView name, StringView type, StringView model, StringView attributes = {}, StringView body = R"(bodyType="Static")") {
                return Node3D(name, "", Format(R"(<component type="RigidBodyComponent" {}/><component type="{}" model="{}" {}/>)", body, type, model, attributes));
            }

            /// Every finding of the component kind on a node named @p node as "severity field: message", sorted, so two lists compare as sets
            static Vector<String> ListOf(const ContentFindings& findings, StringView node) {
                Vector<String> lines;
                for (const ContentFinding& finding : findings.GetKept()) {
                    if (finding.kind == ContentFindingKind::Component && StringView(finding.node).ends_with(node)) {
                        lines.push_back(Format("{} {}: {}", EnumUtils<ContentSeverity>::ToString(finding.severity).data(), finding.field.c_str(), finding.message.c_str()));
                    }
                }
                eastl::sort(lines.begin(), lines.end());
                return lines;
            }
        };

    }  // namespace

    TEST_F(PhysicsFinding3DTest, ABodyWithoutATransformAndOneBelowAMovingBodyAreFoundOnce) {
        constexpr StringView kNaked = R"(<node name="Naked"><components><component type="RigidBodyComponent"/></components></node>)";
        const String rider = Node3D("Rider", "", Format(R"(<component type="RigidBodyComponent"/>{})", kSphere3D));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kNaked, Node3D("Mover", "", R"(<component type="RigidBodyComponent" bodyType="Kinematic"/>)", rider))));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Naked", "", "needs a TransformComponent"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Mover/Rider", "bodyType", "under a moving parent is refused: 'Mover'"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Naked", "", "nothing is simulated"), 0u);
    }

    TEST_F(PhysicsFinding3DTest, AnUnevenScaleAboveABodyAndBetweenItAndAColliderIsFoundOnceEach) {
        const String wing = Node3D("Wing", R"(scaleX="1" scaleY="3" scaleZ="1")", kBox);
        const String hull = Node3D("Hull", "", Format("<component type=\"RigidBodyComponent\"/>{}", kSphere3D), wing);
        const String kid = Node3D("Kid", "", Format("<component type=\"RigidBodyComponent\"/>{}", kSphere3D));
        const String squashed = Node3D("Squashed", R"(scaleX="1" scaleY="2" scaleZ="1")", {}, kid);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, hull, squashed)));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Squashed/Kid", "", "a scale above the body is not even"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Hull/Wing", "", "is not even and positive: no shape is made"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Hull", "", "not even"), 0u);
    }

    TEST_F(PhysicsFinding3DTest, A2DShapeAndAValueOutOfRangeAreFoundOnceAndASensorIsNoFinding) {
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        const String flat = Node3D("Flat", "", R"(<component type="RigidBodyComponent"/><component type="Polygon2DColliderComponent"/>)");
        const String zone = Node3D("Zone", "", Format(R"(<component type="RigidBodyComponent" bodyType="Static"/><component type="SphereColliderComponent" radius="0.5" sensor="true"/>)"));
        const String fast = Node3D("Fast", "", Format(R"(<component type="RigidBodyComponent"><linearVelocity x="0" y="0" z="{}"/></component>{})", kNan, kSphere3D));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, flat, zone, fast)));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Flat", "", "a 2D shape: this scene has a 3D world"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Zone", "sensor", ""), 0u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Fast", "linearVelocity", "taken as 0"), 1u);
    }

    TEST_F(PhysicsFinding3DTest, ASecondWorldAndTheTwoKindsTogetherAreFoundOnceOnTheWorldThatDoesNothing) {
        constexpr StringView kOther = R"(<node name="Other"><components><component type="PhysicsWorld3DComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kOther, Node3D("Ball", "", Format("<component type=\"RigidBodyComponent\"/>{}", kSphere3D)))));
        ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Other", "", "has a PhysicsWorld3DComponent already"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World3D", "", "already"), 0u);

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kWorld3D, Node3D("Ball", "", Format("<component type=\"RigidBodyComponent\"/>{}", kSphere3D)),
                                            Node3D("Flat", "", R"(<component type="RigidBodyComponent"/><component type="Polygon2DColliderComponent"/>)"))));
        findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World3D", "", "a scene is simulated in 2D or in 3D"), 1u);
        // The scene is simulated in 2D: its bodies get the findings of 2D and none of the 3D ones
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Flat", "", "a 2D shape"), 0u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Ball", "", "nothing is simulated"), 0u);
    }

    TEST_F(PhysicsFinding3DTest, AMaskNamingTheLayerOfNoColliderIsWarnedOfOnceAndAKnownLayerIsNot) {
        const String walls = Node3D("Walls", "", R"(<component type="RigidBodyComponent" bodyType="Static"/><component type="SphereColliderComponent" radius="0.5" collisionLayer="Walls"/>)");
        const String body = Node3D("Body", "",
                                   R"(<component type="RigidBodyComponent"/><component type="SphereColliderComponent" radius="0.5">
                <collisionMask><item value="Walls"/><item value="Default"/><item value="Gohsts"/></collisionMask></component>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, walls, body)));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Body", "collisionMask", "'Gohsts' of the mask is the layer of no collider"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Body", "collisionMask", ""), 1u) << "'Walls' and 'Default' are layers of colliders of the scene";
    }

    TEST_F(PhysicsFinding3DTest, ABodyInASceneWithNoWorldComponentIsToldOfBothKinds) {
        ASSERT_NO_FATAL_FAILURE(Load(Node3D("Ball", "", Format("<component type=\"RigidBodyComponent\"/>{}", kSphere3D))));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Ball", "", "no PhysicsWorld2DComponent or PhysicsWorld3DComponent"), 1u);
    }

    TEST_F(PhysicsModelFinding3DTest, EachRefusalOfAModelColliderIsFoundOnceWithTheFieldItNames) {
        const String nodes =
            Format("{}{}{}{}{}{}{}{}{}{}", Node3D("NoModel", "", R"(<component type="RigidBodyComponent" bodyType="Static"/><component type="ConvexHullColliderComponent"/>)"),
                   Shaped("Lost", "ConvexHullColliderComponent", ModelFile("missing.glb")), Shaped("FlatHull", "ConvexHullColliderComponent", ModelFile("flat.glb")),
                   Shaped("EmptyHull", "ConvexHullColliderComponent", ModelFile("empty.glb")), Shaped("EmptyMesh", "MeshColliderComponent", ModelFile("empty.glb")),
                   Shaped("DynamicMesh", "MeshColliderComponent", ModelFile("box.glb"), {}, {}), Shaped("SensorMesh", "MeshColliderComponent", ModelFile("box.glb"), R"(sensor="true")"),
                   Shaped("DensityMesh", "MeshColliderComponent", ModelFile("box.glb"), R"(density="3")"), Shaped("GoodHull", "ConvexHullColliderComponent", ModelFile("box.glb"), {}, {}),
                   Shaped("GoodMesh", "MeshColliderComponent", ModelFile("floor.glb")));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, nodes)));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "NoModel", "model", "'model' is empty"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Lost", "model", "does not load"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "FlatHull", "model", "the hull has no volume"), 1u) << "the engine's own check of the hull";
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "EmptyHull", "model", "no vertices"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "EmptyMesh", "model", "no triangles"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "DynamicMesh", "", "a mesh has no mass, so a dynamic body cannot take it"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "SensorMesh", "sensor", "a mesh has no inside"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "DensityMesh", "density", "does not apply to a mesh"), 1u);
        for (const StringView node : {"NoModel", "Lost", "FlatHull", "EmptyHull", "EmptyMesh", "DynamicMesh", "SensorMesh", "DensityMesh"}) {
            EXPECT_EQ(ListOf(findings, node).size(), 1u) << String(node).c_str() << ": one finding, not one per cause";
        }
        EXPECT_TRUE(ListOf(findings, "GoodHull").empty());
        EXPECT_TRUE(ListOf(findings, "GoodMesh").empty());
    }

    TEST_F(PhysicsModelFinding3DTest, ANodeFileThatNothingAttachedGivesTheListOfTheSameNodesInAScene) {
        const String children =
            Format("{}{}{}", Shaped("Hull", "ConvexHullColliderComponent", ModelFile("flat.glb")), Shaped("Mesh", "MeshColliderComponent", ModelFile("box.glb"), R"(sensor="true" density="3")", {}),
                   Shaped("Lost", "MeshColliderComponent", ModelFile("missing.glb")));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Node3D("Rig", "", {}, children))));
        const ContentFindings inScene = Validate();

        ContentFindings inFile;
        ValidateNodeFileContent("nodes/Rig"_intern, Format(R"(<node name="Rig" contentVersion="{}"><children>{}</children></node>)", kContentVersion, children), {}, inFile);

        for (const StringView node : {"Hull", "Mesh", "Lost"}) {
            const Vector<String> expected = ListOf(inScene, node);
            EXPECT_FALSE(expected.empty()) << String(node).c_str();
            EXPECT_EQ(ListOf(inFile, node), expected) << String(node).c_str();
        }
    }

}  // namespace BECore::Tests
