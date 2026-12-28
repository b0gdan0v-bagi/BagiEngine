// The rules both physics worlds keep alike: a case here has its twin in the other kind of world, or in another test of that kind.

#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kWrongBall = R"(<node name="Ball"><components><component type="TransformComponent"/><component type="RigidBodyComponent"/>
            <component type="SphereColliderComponent" radius="0.5" density="-1"/></components></node>)";

        /// A body no world makes, having no transform, with a dynamic body below it
        constexpr StringView kUnmadeBase = R"(<node name="Base"><components><component type="RigidBodyComponent" bodyType="Static"/></components><children>
            <node name="Rider"><components><component type="TransformComponent"/><component type="RigidBodyComponent"/><component type="SphereColliderComponent" radius="0.5"/></components></node>
            </children></node>)";

        class PhysicsWorldRulesTest : public PhysicsScene3DTest {
        protected:
            void ExpectAWrittenColliderToBeReportedAgain(StringView world) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", world, kWrongBall)));
                LogRecorder log;
                Step(3);
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Error, {"Ball", "'density' is -1"}), 1u);

                Component<SphereColliderComponent>("Ball").OnPropertyWritten("density");
                Step(3);
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Error, {"Ball", "'density' is -1"}), 2u);
            }

            void ExpectAWrittenTypeOfAnUnmadeBodyToReachTheBodiesBelow(StringView world) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", world, kUnmadeBase)));
                LogRecorder log;
                Step(2);
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Error, {"Rider", "moving parent"}), 0u);

                RigidBodyComponent& base = Component<RigidBodyComponent>("Base");
                ASSERT_TRUE(SetProperty(TypedRef::Of(base), "bodyType", PropertyValue(String("Dynamic")), {.allowInterning = true}).has_value());
                // The inspector names no field
                base.OnPropertyWritten({});
                Step(2);
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Error, {"Rider", "moving parent"}), 1u);
            }
        };

    }  // namespace

    TEST_F(PhysicsWorldRulesTest, AWrittenColliderThatIsStillWrongIsReportedAgainIn2D) {
        ExpectAWrittenColliderToBeReportedAgain(kWorld);
    }

    TEST_F(PhysicsWorldRulesTest, AWrittenColliderThatIsStillWrongIsReportedAgainIn3D) {
        ExpectAWrittenColliderToBeReportedAgain(kWorld3D);
    }

    TEST_F(PhysicsWorldRulesTest, ATypeWrittenToABodyNeverMadeReachesTheBodiesBelowIn2D) {
        ExpectAWrittenTypeOfAnUnmadeBodyToReachTheBodiesBelow(kWorld);
    }

    TEST_F(PhysicsWorldRulesTest, ATypeWrittenToABodyNeverMadeReachesTheBodiesBelowIn3D) {
        ExpectAWrittenTypeOfAnUnmadeBodyToReachTheBodiesBelow(kWorld3D);
    }
    TEST_F(PhysicsWorldRulesTest, AWorldThatWaitsIsAFindingOfItsOwnIn2D) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, R"(<node name="Other"><components><component type="PhysicsWorld2DComponent"/></components></node>)")));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Other", "", "has a PhysicsWorld2DComponent already"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World", "", "already"), 0u);
    }

}  // namespace BECore::Tests
