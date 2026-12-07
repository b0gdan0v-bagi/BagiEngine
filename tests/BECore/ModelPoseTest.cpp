#include <BECore/Model/ModelPose.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>
#include <initializer_list>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;
        constexpr float kHalfTurn = std::numbers::pi_v<float>;

        const Vec3 kAxisZ{0.0f, 0.0f, 1.0f};

        void ExpectNear(const Vec3& actual, const Vec3& expected, StringView what = {}) {
            const String label(what);
            EXPECT_NEAR(actual.x, expected.x, kTolerance) << label.c_str();
            EXPECT_NEAR(actual.y, expected.y, kTolerance) << label.c_str();
            EXPECT_NEAR(actual.z, expected.z, kTolerance) << label.c_str();
        }

        void ExpectNear(const Quat& actual, const Quat& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
            EXPECT_NEAR(actual.z, expected.z, kTolerance);
            EXPECT_NEAR(actual.w, expected.w, kTolerance);
        }

        ModelChannel Channel(uint32_t node, ModelChannelPath path, ModelInterpolation interpolation, std::initializer_list<float> times, std::initializer_list<Vec4> values) {
            ModelChannel channel;
            channel.node = node;
            channel.path = path;
            channel.interpolation = interpolation;
            channel.times.assign(times.begin(), times.end());
            channel.values.assign(values.begin(), values.end());
            return channel;
        }

        /// The one node of a model, as @p channel leaves it at @p time
        ModelTransform SampleOneNode(const ModelChannel& channel, float time) {
            ModelPose pose;
            pose.locals.resize(1);
            ModelClip clip;
            clip.channels.push_back(channel);
            SampleClip(clip, time, pose);
            return pose.locals[0];
        }

        /// Two joints one unit apart along Y, under an armature at x 10 that is no joint; bound as they rest
        ModelData Arm() {
            ModelData model;
            model.nodes.resize(3);
            model.nodes[0].rest.translation = {10.0f, 0.0f, 0.0f};
            model.nodes[1].parent = 0;
            model.nodes[2].parent = 1;
            model.nodes[2].rest.translation = {0.0f, 1.0f, 0.0f};
            ModelSkin& skin = model.skins.emplace_back();
            skin.joints = {1, 2};
            skin.inverseBindMatrices = {Mat4::Translation({-10.0f, 0.0f, 0.0f}), Mat4::Translation({-10.0f, -1.0f, 0.0f})};
            return model;
        }

        /// Where the palette of @p model in @p pose takes the vertex @p point of the mesh that follows joint @p joint
        Vec3 Skinned(const ModelData& model, const ModelPose& pose, size_t joint, const Vec3& point) {
            Vector<Mat4> world;
            Vector<Mat4> palette;
            ComputeWorldMatrices(model, pose, world);
            ComputeSkinPalette(model.skins[0], world, palette);
            return At(palette, joint).TransformPoint(point);
        }

    }  // namespace

    TEST(ModelPoseTest, LinearAndStepKeysHoldTheirEnds) {
        const ModelChannel linear = Channel(0, ModelChannelPath::Translation, ModelInterpolation::Linear, {1.0f, 3.0f, 4.0f}, {{0, 0, 0, 0}, {4, 8, 0, 0}, {4, 8, 2, 0}});
        ExpectNear(SampleOneNode(linear, 0.0f).translation, {0.0f, 0.0f, 0.0f}, "before the first key");
        ExpectNear(SampleOneNode(linear, 1.5f).translation, {1.0f, 2.0f, 0.0f}, "between");
        ExpectNear(SampleOneNode(linear, 3.0f).translation, {4.0f, 8.0f, 0.0f}, "at a key");
        ExpectNear(SampleOneNode(linear, 3.5f).translation, {4.0f, 8.0f, 1.0f}, "in the second interval");
        ExpectNear(SampleOneNode(linear, 9.0f).translation, {4.0f, 8.0f, 2.0f}, "after the last key");

        const ModelChannel step = Channel(0, ModelChannelPath::Scale, ModelInterpolation::Step, {1.0f, 3.0f}, {{1, 1, 1, 0}, {2, 3, 4, 0}});
        ExpectNear(SampleOneNode(step, 2.999f).scale, {1.0f, 1.0f, 1.0f}, "up to the next key");
        ExpectNear(SampleOneNode(step, 3.0f).scale, {2.0f, 3.0f, 4.0f}, "from it");
    }

    TEST(ModelPoseTest, ALinearRotationTurnsAtAConstantSpeed) {
        const Quat quarter = Quat::FromAxisAngle(kAxisZ, kHalfTurn * 0.5f);
        const ModelChannel turn = Channel(0, ModelChannelPath::Rotation, ModelInterpolation::Linear, {0.0f, 1.0f}, {{0, 0, 0, 1}, {quarter.x, quarter.y, quarter.z, quarter.w}});
        ExpectNear(SampleOneNode(turn, 0.25f).rotation, Quat::FromAxisAngle(kAxisZ, kHalfTurn * 0.125f));
    }

    TEST(ModelPoseTest, ACubicSplineFollowsItsTangentsOverTheInterval) {
        // In-tangent, value, out-tangent of each key; the outer tangents are never used
        const ModelChannel move =
            Channel(0, ModelChannelPath::Translation, ModelInterpolation::CubicSpline, {0.0f, 2.0f}, {{9, 9, 9, 0}, {0, 0, 0, 0}, {1, 0, 0, 0}, {0, 3, 0, 0}, {4, 0, 0, 0}, {9, 9, 9, 0}});
        ExpectNear(SampleOneNode(move, -1.0f).translation, {0.0f, 0.0f, 0.0f}, "before the first key");
        ExpectNear(SampleOneNode(move, 0.5f).translation, {0.90625f, -0.28125f, 0.0f}, "a quarter of the way");
        ExpectNear(SampleOneNode(move, 1.0f).translation, {2.25f, -0.75f, 0.0f}, "half way");
        ExpectNear(SampleOneNode(move, 2.0f).translation, {4.0f, 0.0f, 0.0f}, "at the last key");

        const ModelChannel turn = Channel(0, ModelChannelPath::Rotation, ModelInterpolation::CubicSpline, {0.0f, 1.0f}, {{}, {0, 0, 0, 1}, {}, {}, {0, 0, 1, 0}, {}});
        // The spline gives (0, 0, 0.15625, 0.84375), which is not unit
        ExpectNear(SampleOneNode(turn, 0.25f).rotation, {0.0f, 0.0f, 0.1820886f, 0.9832822f});
    }

    TEST(ModelPoseTest, ATurnOfAJointCarriesWhatHangsFromIt) {
        const ModelData model = Arm();
        const Vec3 tip{10.0f, 2.0f, 0.0f};
        ModelClip bend;
        bend.channels.push_back(Channel(2, ModelChannelPath::Rotation, ModelInterpolation::Linear, {0.0f, 1.0f}, {{0, 0, 0, 1}, {0, 0, 1, 0}}));
        ModelPose pose;
        ResetToRest(model, pose);
        ExpectNear(Skinned(model, pose, 1, tip), tip, "bound as it rests");

        SampleClip(bend, 0.5f, pose);
        ExpectNear(Skinned(model, pose, 1, tip), {9.0f, 1.0f, 0.0f}, "a quarter turn of the second joint");
        ExpectNear(Skinned(model, pose, 0, tip), tip, "the first joint did not move");
        SampleClip(bend, 1.0f, pose);
        ExpectNear(Skinned(model, pose, 1, tip), {10.0f, 0.0f, 0.0f}, "a half turn");

        // A second clip on the first joint, over what the first one left
        const Quat quarter = Quat::FromAxisAngle(kAxisZ, kHalfTurn * 0.5f);
        ModelClip lean;
        lean.channels.push_back(Channel(1, ModelChannelPath::Rotation, ModelInterpolation::Step, {0.0f}, {{quarter.x, quarter.y, quarter.z, quarter.w}}));
        SampleClip(bend, 0.5f, pose);
        SampleClip(lean, 0.0f, pose);
        ExpectNear(Skinned(model, pose, 1, tip), {9.0f, -1.0f, 0.0f}, "both joints turned");
    }

    TEST(ModelPoseTest, AnAncestorThatIsNoJointMovesTheSkin) {
        ModelData model = Arm();
        const Vec3 tip{10.0f, 2.0f, 0.0f};
        ModelPose pose;
        ResetToRest(model, pose);

        pose.locals[0].translation = {10.0f, 0.0f, 5.0f};
        ExpectNear(Skinned(model, pose, 1, tip), {10.0f, 2.0f, 5.0f}, "moved");

        pose.locals[0].scale = {1.0f, 2.0f, 1.0f};
        pose.locals[0].rotation = Quat::FromAxisAngle(kAxisZ, kHalfTurn * 0.5f);
        ExpectNear(Skinned(model, pose, 1, tip), {6.0f, 0.0f, 5.0f}, "scaled, then turned, then moved");

        model.nodes[0].matrix = Mat4::Translation({0.0f, 0.0f, -1.0f});
        ExpectNear(Skinned(model, pose, 1, tip), {0.0f, 2.0f, -1.0f}, "a matrix node ignores the pose");
    }

    TEST(ModelPoseTest, ABlendMovesTowardTheTargetInsideItsMask) {
        ModelPose pose;
        pose.locals.resize(2);
        ModelPose target = pose;
        for (ModelTransform& local : target.locals) {
            local.translation = {4.0f, 0.0f, 0.0f};
            local.scale = {3.0f, 3.0f, 3.0f};
            local.rotation = Quat::FromAxisAngle(kAxisZ, kHalfTurn * 0.5f);
        }
        const bool mask[] = {false, true};
        BlendPose(pose, target, 0.25f, mask);
        ExpectNear(pose.locals[0].translation, {}, "outside the mask");
        ExpectNear(pose.locals[1].translation, {1.0f, 0.0f, 0.0f});
        ExpectNear(pose.locals[1].scale, {1.5f, 1.5f, 1.5f});
        ExpectNear(pose.locals[1].rotation, Quat::FromAxisAngle(kAxisZ, kHalfTurn * 0.125f));

        BlendPose(pose, target, 0.0f);
        ExpectNear(pose.locals[0].translation, {}, "a weight of 0");
        BlendPose(pose, target, 2.0f);
        ExpectNear(pose.locals[0].translation, {4.0f, 0.0f, 0.0f}, "no further than the target");
    }

    TEST(ModelPoseTest, AMaskTakesEveryNamedNodeAndAllBelowIt) {
        ModelData model;
        model.nodes.resize(5);
        model.nodes[1].name = "arm"_intern;
        model.nodes[1].parent = 0;
        model.nodes[2].parent = 1;
        model.nodes[3].name = "leg"_intern;
        model.nodes[3].parent = 0;
        model.nodes[4].name = "arm"_intern;
        model.nodes[4].parent = 3;
        EXPECT_EQ(FindNode(model, "leg"_intern), Optional<uint32_t>(3u));
        EXPECT_FALSE(FindNode(model, {}).has_value()) << "not a node without a name";

        const PoolString joints[] = {"arm"_intern, "tail"_intern, PoolString{}};
        Vector<bool> mask;
        MakeNodeMask(model, joints, mask);
        EXPECT_EQ(mask, (Vector<bool>{false, true, true, false, true}));
    }

}  // namespace BECore::Tests
