#include <BECore/Model/GltfImport.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        std::expected<ModelData, String> Import(const GlbBuilder& builder, StringView members) {
            const Vector<uint8_t> file = builder.Build(members);
            return ImportGlb({file.data(), file.size()});
        }

        void ExpectRefused(const std::expected<ModelData, String>& model, StringView why) {
            ASSERT_FALSE(model.has_value()) << String(why).c_str();
            EXPECT_TRUE(Contains(model.error(), why)) << model.error().c_str();
        }

        /// One triangle moved by joint @p joint, as the mesh of the members of a document
        String SkinnedTriangle(GlbBuilder& builder, uint8_t joint) {
            const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
            const uint32_t joints = builder.Accessor<uint8_t>("VEC4", {joint, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
            const uint32_t weights = builder.Accessor<float>("VEC4", {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});
            return Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{},"JOINTS_0":{},"WEIGHTS_0":{}}}}}]}}])", positions, joints, weights);
        }

        /// The members of one animation of one channel on node 0
        String OneChannel(StringView path, uint32_t input, uint32_t output, StringView interpolation = "LINEAR", StringView node = R"({})") {
            return Format(R"("nodes":[{}],"animations":[{{"samplers":[{{"input":{},"output":{},"interpolation":"{}"}}],"channels":[{{"sampler":0,"target":{{"node":0,"path":"{}"}}}}]}}])", node, input,
                          output, interpolation, path);
        }

    }  // namespace

    TEST(GltfAnimationImportTest, AChildListedBeforeItsParentKeepsSkinsAndChannelsOnTheirNodes) {
        GlbBuilder builder;
        const String mesh = SkinnedTriangle(builder, 1);
        // Two matrices that move by (1, 2, 3) and by (4, 5, 6), column by column
        const uint32_t inverseBind = builder.Accessor<float>("MAT4", {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 4, 5, 6, 1});
        const uint32_t times = builder.Accessor<float>("SCALAR", {0.0f});
        const uint32_t values = builder.Accessor<float>("VEC3", {7.0f, 8.0f, 9.0f});
        const String members = Format(R"({},"nodes":[{{"name":"tip"}},{{"name":"root","children":[2]}},{{"name":"middle","children":[0]}},{{"name":"body","mesh":0,"skin":0}}],)"
                                      R"("skins":[{{"joints":[0,2],"inverseBindMatrices":{}}}],)"
                                      R"("animations":[{{"samplers":[{{"input":{},"output":{}}}],"channels":[{{"sampler":0,"target":{{"node":0,"path":"translation"}}}}]}}])",
                                      mesh, inverseBind, times, values);

        const ModelData model = Require(Import(builder, members));

        ASSERT_EQ(model.nodes.size(), 4u);
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            EXPECT_TRUE(!model.nodes[i].parent || *model.nodes[i].parent < i) << "node " << i;
        }
        const auto nameOf = [&](uint32_t node) { return At(model.nodes, node).name; };
        const ModelSkin& skin = At(model.skins, 0);
        ASSERT_EQ(skin.joints.size(), 2u);
        EXPECT_EQ(nameOf(skin.joints[0]), "tip"_intern);
        EXPECT_EQ(nameOf(skin.joints[1]), "middle"_intern);
        EXPECT_EQ(nameOf(Require(At(model.nodes, skin.joints[0]).parent)), "middle"_intern);
        EXPECT_EQ(nameOf(Require(At(model.nodes, skin.joints[1]).parent)), "root"_intern);
        ASSERT_EQ(skin.inverseBindMatrices.size(), 2u);
        EXPECT_EQ(skin.inverseBindMatrices[1].TransformPoint({}), Vec3(4.0f, 5.0f, 6.0f));
        EXPECT_EQ(nameOf(At(At(model.clips, 0).channels, 0).node), "tip"_intern);
    }

    TEST(GltfAnimationImportTest, ARestTransformIsPartsOrTheMatrixAsGiven) {
        const ModelData model = Require(Import(GlbBuilder(), R"("nodes":[{"translation":[1,2,3],"rotation":[0,0,2,0],"scale":[4,5,6]},)"
                                                             R"({"matrix":[1,0,0,0,0,1,0,0,0,0,1,0,7,8,9,1]},{"rotation":[0,0,0,0]}],"skins":[{"joints":[1]}])"));

        const ModelNode& parts = At(model.nodes, 0);
        EXPECT_EQ(parts.rest.translation, Vec3(1.0f, 2.0f, 3.0f));
        EXPECT_EQ(parts.rest.rotation, Quat(0.0f, 0.0f, 1.0f, 0.0f)) << "made unit";
        EXPECT_EQ(parts.rest.scale, Vec3(4.0f, 5.0f, 6.0f));
        EXPECT_FALSE(parts.matrix.has_value());
        EXPECT_EQ(Require(At(model.nodes, 1).matrix).TransformPoint({}), Vec3(7.0f, 8.0f, 9.0f));
        EXPECT_EQ(At(model.nodes, 2).rest.rotation, Quat::Identity()) << "a zero quaternion turns nothing";
        EXPECT_EQ(At(At(model.skins, 0).inverseBindMatrices, 0), Mat4::Identity()) << "absent matrices";
    }

    TEST(GltfAnimationImportTest, ClipsKeepTheirKeys) {
        GlbBuilder builder;
        const uint32_t early = builder.Accessor<float>("SCALAR", {0.0f, 0.5f});
        const uint32_t late = builder.Accessor<float>("SCALAR", {1.0f, 2.5f});
        const uint32_t moves = builder.Accessor<float>("VEC3", {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f});
        // A half turn about Z and no turn, as normalized shorts
        const uint32_t turns = builder.Accessor<int16_t>("VEC4", {0, 0, 32767, 0, 0, 0, 0, 32767}, true);
        // Per key: in-tangent, value, out-tangent
        const uint32_t cubic = builder.Accessor<float>("VEC4", {0, 0, 9, 0, 0, 0, 0, 2, 0, 0, 8, 0, 0, 0, 7, 0, 0, 3, 0, 0, 0, 0, 6, 0});
        const String members = Format(R"("nodes":[{{}},{{}}],"animations":[{{"name":"walk","samplers":[{{"input":{0},"output":{2},"interpolation":"STEP"}},{{"input":{1},"output":{3}}}],)"
                                      R"("channels":[{{"sampler":0,"target":{{"node":0,"path":"scale"}}}},{{"sampler":1,"target":{{"node":1,"path":"rotation"}}}},)"
                                      R"({{"sampler":0,"target":{{"node":1,"path":"weights"}}}},{{"sampler":0,"target":{{"path":"translation"}}}}]}},)"
                                      R"({{"samplers":[{{"input":{0},"output":{4},"interpolation":"CUBICSPLINE"}}],"channels":[{{"sampler":0,"target":{{"node":0,"path":"rotation"}}}}]}}])",
                                      early, late, moves, turns, cubic);

        const ModelData model = Require(Import(builder, members));

        ASSERT_EQ(model.clips.size(), 2u);
        const ModelClip& walk = model.clips[0];
        EXPECT_EQ(walk.name, "walk"_intern);
        EXPECT_EQ(walk.duration, 2.5f);
        ASSERT_EQ(walk.channels.size(), 2u);
        EXPECT_EQ(walk.channels[0].path, ModelChannelPath::Scale);
        EXPECT_EQ(walk.channels[0].interpolation, ModelInterpolation::Step);
        EXPECT_EQ(walk.channels[0].times, (Vector<float>{0.0f, 0.5f}));
        EXPECT_EQ(At(walk.channels[0].values, 1), Vec4(4.0f, 5.0f, 6.0f, 0.0f));
        EXPECT_EQ(walk.channels[1].interpolation, ModelInterpolation::Linear);
        EXPECT_EQ(At(walk.channels[1].values, 0), Vec4(0.0f, 0.0f, 1.0f, 0.0f));
        EXPECT_EQ(model.warnings.size(), 2u) << "the weights channel and the channel without a node";

        const ModelClip& second = model.clips[1];
        EXPECT_EQ(second.name, "clip1"_intern);
        EXPECT_EQ(second.duration, 0.5f);
        const ModelChannel& spline = At(second.channels, 0);
        ASSERT_EQ(spline.values.size(), 6u);
        EXPECT_EQ(spline.values[0], Vec4(0.0f, 0.0f, 9.0f, 0.0f)) << "a tangent is as the file gives it";
        EXPECT_EQ(spline.values[1], Vec4(0.0f, 0.0f, 0.0f, 1.0f)) << "a value is made unit";
        EXPECT_EQ(spline.values[3], Vec4(0.0f, 0.0f, 7.0f, 0.0f));
        EXPECT_EQ(spline.values[4], Vec4(0.0f, 1.0f, 0.0f, 0.0f));
    }

    TEST(GltfAnimationImportTest, ASkinOverTheJointLimitIsRefused) {
        const auto import = [](uint32_t joints) {
            String list = "0";
            for (uint32_t i = 1; i < joints; ++i) {
                list += ",0";
            }
            return Import(GlbBuilder(), Format(R"("nodes":[{{}}],"skins":[{{"joints":[{}]}}])", list));
        };
        EXPECT_TRUE(import(kMaxSkinJoints).has_value());
        ExpectRefused(import(kMaxSkinJoints + 1), "at most 128");
    }

    TEST(GltfAnimationImportTest, ASkeletonThatCannotBeUsedIsRefused) {
        const auto nodes = [](StringView members) { return Import(GlbBuilder(), members); };
        ExpectRefused(nodes(R"("nodes":[{"children":[2]},{"children":[2]},{}])"), "two parents");
        ExpectRefused(nodes(R"("nodes":[{},{"children":[2]},{"children":[1]}])"), "cycle");
        ExpectRefused(nodes(R"("nodes":[{"children":[0]}])"), "cycle");
        ExpectRefused(nodes(R"("nodes":[{"children":[1]}])"), "index into 1");
        ExpectRefused(nodes(R"("nodes":[{"mesh":0}])"), "'mesh' is 0, and there are 0");
        ExpectRefused(nodes(R"("nodes":[{"skin":0}])"), "'skin' is 0, and there are 0");
        ExpectRefused(nodes(R"("nodes":[{}],"skins":[{"joints":[1]}])"), "index into 1");
        ExpectRefused(nodes(R"("nodes":[{}],"skins":[{"joints":[]}])"), "no joints");

        GlbBuilder builder;
        const String mesh = SkinnedTriangle(builder, 1);
        const uint32_t one = builder.Accessor<float>("MAT4", {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
        ExpectRefused(Import(builder, Format(R"({},"nodes":[{{"mesh":0,"skin":0}}],"skins":[{{"joints":[0]}}])", mesh)), "names joint 1, and skin 0 has 1");
        ExpectRefused(Import(builder, Format(R"("nodes":[{{}}],"skins":[{{"joints":[0,0],"inverseBindMatrices":{}}}])", one)), "1 inverse bind matrices for 2 joints");
    }

    TEST(GltfAnimationImportTest, AClipThatCannotBeSampledIsRefused) {
        GlbBuilder builder;
        const uint32_t times = builder.Accessor<float>("SCALAR", {0.0f, 1.0f});
        const uint32_t same = builder.Accessor<float>("SCALAR", {1.0f, 1.0f});
        const uint32_t negative = builder.Accessor<float>("SCALAR", {-1.0f, 1.0f});
        const uint32_t values = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f});
        const Vector<float> many(kMaxModelKeys + 1, 0.0f);
        const uint32_t tooMany = builder.Accessor<float>("SCALAR", Span<const float>(many.data(), many.size()));

        ExpectRefused(Import(builder, OneChannel("translation", same, values)), "do not increase");
        ExpectRefused(Import(builder, OneChannel("translation", negative, values)), "do not increase");
        ExpectRefused(Import(builder, OneChannel("translation", times, values, "CUBICSPLINE")), "2 values for 2 keys");
        ExpectRefused(Import(builder, OneChannel("rotation", times, values)), "values of a Rotation are Vec3");
        ExpectRefused(Import(builder, OneChannel("translation", times, values, "CUBIC")), "not LINEAR, STEP or CUBICSPLINE");
        ExpectRefused(Import(builder, OneChannel("colour", times, values)), "'path' is not");
        ExpectRefused(Import(builder, OneChannel("translation", times, values, "LINEAR", R"({"matrix":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]})")), "has a matrix");
        ExpectRefused(Import(builder, OneChannel("translation", tooMany, values)), "more than");
    }

}  // namespace BECore::Tests
