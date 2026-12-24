#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Math/QuatDegrees.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/SceneControlPutFixture.h>

namespace BECore::Tests {

    namespace {

        // `Written` holds a turn as a content file must not: degrees are no form of one
        constexpr const char* kTurnScene = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Box"><components><component type="TransformComponent" x="10" y="20" /></components></node>
  <node name="Written"><components><component type="TransformComponent" rotation="45" /></components></node>
  <node name="Bare" />
</nodes></scene></scenes></SceneManager>
)";

        constexpr StringView kAtRest = R"("rotation":{"w":1.0,"x":0.0,"y":0.0,"z":0.0})";

        class SceneControlTurnTest : public ScenePutFixture {
        protected:
            void SetUp() override {
                LoadScene(kTurnScene);
                RegisterSceneControl(_service, [this] { return _active; }, [this] { return _authoring; }, &_history);
            }

            /// `scene_set` of the rotation of `Box`; @p value is a JSON value
            ControlReply Set(StringView value) {
                return Call("scene_set", Format(R"({{"node":"Box","component":"TransformComponent","path":"rotation","value":{}}})", value));
            }

            Quat Rotation(StringView node = "Box") {
                return Require(Node(node).GetComponent<TransformComponent>()).GetRotation();
            }
        };

    }  // namespace

    TEST_F(SceneControlTurnTest, SetTakesDegreesAboutZOrThreeAnglesAndAnswersTheAngles) {
        struct Write {
            StringView value;
            StringView answer;
            Quat held;
        };
        for (const Write& write :
             {Write{"45", R"("0,0,45")", QuatFromZDegrees(45.0f)}, Write{"270", R"("0,0,-90")", QuatFromZDegrees(270.0f)},
              Write{R"("30,0,0")", R"("30,0,0")", QuatFromEulerDegrees({30.0f, 0.0f, 0.0f})}, Write{R"(" 10, 20.5 ,30 ")", R"("10,20.5,30")", QuatFromEulerDegrees({10.0f, 20.5f, 30.0f})}}) {
            const ControlReply reply = Set(write.value);

            ASSERT_TRUE(reply.IsOk()) << String(write.value).c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_EQ(RawOf(reply.Result(), "value"), write.answer) << String(write.value).c_str();
            EXPECT_EQ(Rotation(), write.held) << String(write.value).c_str();
        }
    }

    TEST_F(SceneControlTurnTest, SetOfATurnIsOneStepAndTheAnswerWrittenBackIsNone) {
        const ControlReply reply = Set("45");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);

        ASSERT_TRUE(Set(RawOf(reply.Result(), "value")).IsOk());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Rotation(), Quat::Identity());
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(SceneControlTurnTest, SetStillWritesALeafOfTheQuaternion) {
        const ControlReply reply = Call("scene_set", R"({"node":"Box","component":"TransformComponent","path":"rotation.z","value":0.5})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(Rotation(), (Quat{0.0f, 0.0f, 0.5f, 1.0f}));
    }

    TEST_F(SceneControlTurnTest, SetRefusesWhatIsNoTurnAndNamesBothForms) {
        for (const StringView value : {"true", R"("45")", R"("1,2")", R"("1,2,3,4")", R"("1,2,")", R"("a,b,c")", R"("nan,0,0")", R"("0,inf,0")", "1e39"}) {
            const ControlReply reply = Set(value);

            EXPECT_EQ(reply.ErrorCode(), "type_mismatch") << String(value).c_str();
            EXPECT_NE(reply.ErrorMessage().find("a number about Z or a text \"x,y,z\""), String::npos) << reply.ErrorMessage().c_str();
        }
        EXPECT_EQ(Rotation(), Quat::Identity());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneControlTurnTest, PutTakesDegreesInAChangedComponent) {
        const String before = Snapshot("Box");

        const ControlReply reply = Put("Box", With(before, kAtRest, R"("rotation":90)"));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(Rotation(), QuatFromZDegrees(90.0f));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Snapshot("Box"), before);

        // The snapshot holds the quaternion, and put back it changes nothing
        ASSERT_TRUE(Set(R"("10,20,30")").IsOk());
        const size_t steps = _history.GetSteps().GetStepCount();
        const ControlReply same = Put("Box", Snapshot("Box"));
        ASSERT_TRUE(same.IsOk()) << same.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(same.Result(), "changed"), false);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), steps);
    }

    TEST_F(SceneControlTurnTest, PutTakesDegreesInAnAddedComponentAndANewNode) {
        const ControlReply added = Put("Bare", R"({"components":[{"type":"TransformComponent","rotation":"0,0,90"}]})");
        ASSERT_TRUE(added.IsOk()) << added.ErrorMessage().c_str();
        EXPECT_EQ(Rotation("Bare"), QuatFromEulerDegrees({0.0f, 0.0f, 90.0f}));

        const ControlReply made = Put("Bare", R"({"children":[{"name":"Turned","components":[{"type":"TransformComponent","rotation":-45}]}]})");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(Rotation("Turned"), QuatFromZDegrees(-45.0f));
    }

    TEST_F(SceneControlTurnTest, PutRefusesWhatIsNoTurn) {
        ExpectRefused("Box", With(Snapshot("Box"), kAtRest, R"("rotation":"sideways")"), "bad_snapshot", "rotation");
        ExpectRefused("Bare", R"({"components":[{"type":"TransformComponent","rotation":true}]})", "bad_snapshot", "rotation");
    }

    TEST_F(SceneControlTurnTest, AFileAndAReaderThatWasNotToldTakeNoDegrees) {
        EXPECT_EQ(Rotation("Written"), Quat::Identity());

        JsonDeserializer reader;
        reader.Load(StringView(R"({"rotation":45})"));
        TransformComponent transform;
        transform.Deserialize(reader);
        EXPECT_TRUE(reader.HasErrors());
        EXPECT_EQ(transform.GetRotation(), Quat::Identity());
    }

}  // namespace BECore::Tests
