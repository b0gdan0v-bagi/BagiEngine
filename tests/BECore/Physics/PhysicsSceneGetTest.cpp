// The `live` member of a `scene_get` of a RigidBodyComponent: what the body has reached, beside the fields that keep what was written

#include <BECore/Control/ControlService.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/SceneControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        class PhysicsSceneGetTest : public PhysicsScene3DTest {
        protected:
            void SetUp() override {
                PhysicsScene3DTest::SetUp();
                RegisterSceneControl(service, [this] { return &Main(); }, {});
            }

            /// The `result` of a `scene_get` of the whole component of a node
            JsonView Get(StringView node, StringView component = "RigidBodyComponent") {
                reply = CallControlText(service, 1, "scene_get", Format(R"({{"node":"{}","component":"{}"}})", node, component));
                return reply.Result();
            }

            static double NumberOf(const JsonView& live, StringView vector, StringView axis) {
                return Require(MemberOf(MemberOf(live, vector), axis).AsDouble());
            }

            ControlService service;
            ControlReply reply;
        };

    }  // namespace

    TEST_F(PhysicsSceneGetTest, ALiveVelocityIsBesideTheWrittenOneIn2DAnd3D) {
        for (const bool threeD : {false, true}) {
            SCOPED_TRACE(threeD ? "3D" : "2D");
            const String nodes = threeD ? Format("{}{}", kWorld3D, ContactBall3D("Ball", 0.0f, 5.0f, {}, R"(angularDamping="0")")) : Format("{}{}", kWorld, kBall);
            ASSERT_NO_FATAL_FAILURE(Load(nodes));
            Component<RigidBodyComponent>("Ball").SetAngularVelocity({0.0f, 0.0f, 1.0f});
            Step(4);

            const JsonView answer = Get("Ball");

            const JsonView live = MemberOf(answer, "live");
            ASSERT_TRUE(live.IsObject()) << reply.Text().data();
            EXPECT_EQ(BoolOf(live, "awake"), Optional<bool>(true));
            // Gravity is +Y in the 2D world and -Y in the 3D one
            EXPECT_GT(NumberOf(live, "linearVelocity", "y") * (threeD ? -1.0 : 1.0), 0.0);
            EXPECT_NEAR(NumberOf(live, "angularVelocity", "z"), 1.0, 0.05);
            EXPECT_EQ(Require(MemberOf(MemberOf(MemberOf(answer, "fields"), "linearVelocity"), "y").AsDouble()), 0.0);
        }
    }

    TEST_F(PhysicsSceneGetTest, ThereIsNoLiveMemberWithoutABodyThatIsSwitchedOnNorForAnotherComponent) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kBall)));

        EXPECT_FALSE(MemberOf(Get("Ball"), "live").IsValid()) << "no world is built before a step";
        ASSERT_TRUE(Get("Ball").IsObject()) << reply.Text().data();

        Step();
        EXPECT_TRUE(MemberOf(Get("Ball"), "live").IsObject());
        EXPECT_FALSE(MemberOf(Get("Ball", "TransformComponent"), "live").IsValid());

        Component<RigidBodyComponent>("Ball").SetEnabled(false);
        EXPECT_FALSE(MemberOf(Get("Ball"), "live").IsValid());
    }

}  // namespace BECore::Tests
