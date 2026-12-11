// The collision layers and masks of 3D colliders: each shape has its own, and two shapes meet only where each layer is in the other's mask.

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kRest = 0.05f;  // how far a resting shape may sit from where its sides touch, in metres: Jolt lets shapes overlap by its slop
        constexpr int kSettle3D = 5 * kStepsPerSecond;
        constexpr int kEarly = 5;

        /// A floor of 20 by 1 by 20 metres whose top is at y = 0, of the default layer
        constexpr StringView kFloor3D = R"(<node name="Floor"><components><component type="TransformComponent" y="-0.5"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent"><size x="20" y="1" z="20"/></component></components></node>)";

        /// The element of a collider's mask naming @p layers
        String MaskXml(Span<const StringView> layers) {
            String items;
            for (const StringView layer : layers) {
                items += Format(R"(<item value="{}"/>)", layer);
            }
            return layers.empty() ? String() : Format("<collisionMask>{}</collisionMask>", items);
        }

        /// A ball of radius 0.5 at (0, @p y, 0) whose collider is of the layer @p layer and meets @p mask
        String Ball(StringView name, float y, StringView layer, Span<const StringView> mask) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" y="{}"/><component type="RigidBodyComponent"/>
                <component type="SphereColliderComponent" radius="0.5" collisionLayer="{}">{}</component></components></node>)",
                          name, y, layer, MaskXml(mask));
        }

        /// A body at (@p x, @p y, 0) of two balls one above the other, 1.5 metres apart: "Low" of the layer Red and "High" of the layer Blue
        String Column(StringView name, float x, float y) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent"/></components><children>
                <node name="{}Low"><components><component type="TransformComponent"/><component type="SphereColliderComponent" radius="0.5" collisionLayer="Red"/></components></node>
                <node name="{}High"><components><component type="TransformComponent" y="1.5"/><component type="SphereColliderComponent" radius="0.5" collisionLayer="Blue"/></components></node>
                </children></node>)",
                          name, x, y, name, name);
        }

        /// A static plate 6 by 1 by 6 metres at (@p x, -0.5, 0) of the layer @p layer that meets @p mask
        String Plate(StringView name, float x, StringView layer, Span<const StringView> mask) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="-0.5"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent" collisionLayer="{}"><size x="6" y="1" z="6"/>{}</component></components></node>)",
                          name, x, layer, MaskXml(mask));
        }

        class PhysicsLayer3DTest : public PhysicsScene3DTest {
        protected:
            float HeightOf(StringView node) const {
                return Require(Node(node).FindTransform()).GetPosition().y;
            }

            void WriteLayer(StringView node, StringView layer) {
                SphereColliderComponent& collider = Component<SphereColliderComponent>(node);
                ASSERT_TRUE(SetProperty(TypedRef::Of(collider), "collisionLayer", PropertyValue(String(layer)), {.allowInterning = true}).has_value());
                collider.OnPropertyWritten("collisionLayer");
            }

            /// Loads the floor and two balls, "Upper" above "Lower", with the layers and masks given, and steps @p steps
            void LoadPair(StringView upperLayer, Span<const StringView> upperMask, StringView lowerLayer, Span<const StringView> lowerMask, int steps) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, kFloor3D, Ball("Lower", 0.5f, lowerLayer, lowerMask), Ball("Upper", 4.0f, upperLayer, upperMask))));
                Step(steps);
            }
        };

        constexpr Span<const StringView> kAnyLayer{};
        constexpr StringView kDefaultAndRed[] = {"Default", "Red"};
        constexpr StringView kDefaultAndBlue[] = {"Default", "Blue"};
        constexpr StringView kDefaultOnly[] = {"Default"};
        constexpr StringView kRedOnly[] = {"Red"};
        constexpr StringView kBlueOnly[] = {"Blue"};

    }  // namespace

    TEST_F(PhysicsLayer3DTest, TwoBallsWhoseMasksExcludeEachOtherFallThroughEachOtherAndStopOnTheFloor) {
        LoadPair("Red", kDefaultAndRed, "Blue", kDefaultAndBlue, kSettle3D);

        EXPECT_NEAR(HeightOf("Upper"), 0.5f, kRest);
        EXPECT_NEAR(HeightOf("Lower"), 0.5f, kRest);
    }

    TEST_F(PhysicsLayer3DTest, EachLayerMustBeInTheMaskOfTheOtherSoOneSidedExclusionStillLetsThemPass) {
        // Upper does not meet Blue, though Lower meets everything
        LoadPair("Red", kDefaultOnly, "Blue", kAnyLayer, kSettle3D);

        EXPECT_NEAR(HeightOf("Upper"), 0.5f, kRest);
        EXPECT_NEAR(HeightOf("Lower"), 0.5f, kRest);
    }

    TEST_F(PhysicsLayer3DTest, BallsThatNameEachOthersLayersMeetAndAnEmptyMaskMeetsEveryLayer) {
        constexpr StringView kDefaultAndBlueAndRed[] = {"Default", "Blue", "Red"};
        LoadPair("Red", kDefaultAndBlueAndRed, "Blue", kDefaultAndBlueAndRed, kSettle3D);
        EXPECT_NEAR(HeightOf("Upper"), 1.5f, kRest);
        EXPECT_NEAR(HeightOf("Lower"), 0.5f, kRest);

        LoadPair("Red", kAnyLayer, "Blue", kDefaultAndRed, kSettle3D);
        EXPECT_NEAR(HeightOf("Upper"), 1.5f, kRest);
    }

    TEST_F(PhysicsLayer3DTest, ABodyWithTwoCollidersOfDifferentLayersIsBlockedByOneThingAndNotByAnother) {
        // A plate that meets only Blue lets the low ball of a column through and holds the high one; a plate that meets only Red does the reverse
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}{}{}{}", kWorld3D, Plate("BluePlate", 0.0f, "PlateA", kBlueOnly), Column("Blocked", 0.0f, 4.0f), Plate("RedPlate", 20.0f, "PlateB", kRedOnly), Column("Held", 20.0f, 4.0f))));
        Step(kSettle3D);

        // The origin of the body is the centre of the low ball: it sank 1.5 metres to put the high one on the plate
        EXPECT_NEAR(HeightOf("Blocked"), -1.0f, kRest);
        EXPECT_NEAR(HeightOf("Held"), 0.5f, kRest);
    }

    TEST_F(PhysicsLayer3DTest, AWriteOfALayerAtRunTimeChangesWhatTheBallMeets) {
        // Upper is of a layer the mask of Lower leaves out, so it falls through
        LoadPair("Ghost", kAnyLayer, "Solid", kDefaultOnly, kEarly);
        Step(kSettle3D);
        EXPECT_NEAR(HeightOf("Upper"), 0.5f, kRest);

        LoadPair("Ghost", kAnyLayer, "Solid", kDefaultOnly, kEarly);
        WriteLayer("Upper", "Default");
        Step(kSettle3D);
        EXPECT_NEAR(HeightOf("Upper"), 1.5f, kRest);
    }

    TEST_F(PhysicsLayer3DTest, ARemovedColliderLeavesTheLayersOfTheOthersWorkingAndABuiltAnewWorldKeepsThem) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Plate("BluePlate", 0.0f, "PlateA", kBlueOnly), Column("Blocked", 0.0f, 4.0f))));
        Step(kEarly);

        Node("Blocked").RemoveChild(&Node("BlockedLow"));
        Step(kSettle3D);
        EXPECT_NEAR(HeightOf("Blocked"), -1.0f, kRest);

        LoadPair("Red", kDefaultAndRed, "Blue", kDefaultAndBlue, kEarly);
        Component<PhysicsWorld3DComponent>("World3D").SetMaxBodies(64);
        EXPECT_FALSE(Physics3D().IsBuilt());
        Step(kSettle3D);
        EXPECT_NEAR(HeightOf("Upper"), 0.5f, kRest);
    }

}  // namespace BECore::Tests
