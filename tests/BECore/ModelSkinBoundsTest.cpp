#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelAnimator.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelRenderData.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Of every clip, the poses at so many moments evenly apart: many more than the keys, so the moments between them are seen too
        constexpr uint32_t kMomentsPerClip = 241;
        constexpr float kStep = 1.0f / 60.0f;
        constexpr uint32_t kFramesOfALayeredRun = 600;

        /// The figure of the stress crowd: one skinned mesh, clips idle, walk and wave, a joint `spine`
        ModelData Figure() {
            const Vector<uint8_t> bytes = ReadFileBytes(Path(__FILE__).Parent().Parent().Parent() / "tools" / "stress" / "assets" / "models" / "crowd_figure.glb");
            auto model = ImportGlb({bytes.data(), bytes.size()});
            return model ? std::move(*model) : ModelData{};
        }

        /// The box of every skinned primitive in @p pose (the figure has no other)
        ModelBounds PosedBox(const ModelData& model, const ModelPose& pose) {
            Vector<Mat4> world;
            ComputeWorldMatrices(model, pose, world);
            Vector<Vector<Mat4>> palettes(model.skins.size());
            for (size_t skin = 0; skin < model.skins.size(); ++skin) {
                ComputeSkinPalette(model.skins[skin], {world.data(), world.size()}, palettes[skin]);
            }
            return Require(ComputePosedBounds(model, ComputeMeshBounds(model), {world.data(), world.size()}, {palettes.data(), palettes.size()}));
        }

        void ExpectInside(const ModelBounds& inner, const ModelBounds& outer, StringView what) {
            EXPECT_TRUE(inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.min.z >= outer.min.z && inner.max.x <= outer.max.x && inner.max.y <= outer.max.y &&
                        inner.max.z <= outer.max.z)
                << what.data();
        }

        /// One triangle moved by one joint, and a node without a skin that shows it again
        ModelData OneTriangle(bool skinned) {
            ModelData model;
            ModelPrimitive primitive;
            primitive.mesh.vertices.resize(3);
            primitive.mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
            primitive.mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
            primitive.mesh.indices = {0, 1, 2};
            if (skinned) {
                primitive.influences.resize(3, ModelSkinInfluence{{0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}});
            }
            model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
            ModelNode node;
            node.mesh = 0u;
            if (skinned) {
                node.skin = 0u;
                model.skins.push_back(ModelSkin{{0}, {Mat4::Identity()}});
            }
            model.nodes.push_back(std::move(node));
            return model;
        }

        /// A clip of @p keys moments over one second that moves node 0 from @p from to @p to, turned by @p turn and scaled by @p scale
        ModelClip Clip(uint32_t keys, Vec3 from, Vec3 to, Vec4 turn, float scale) {
            ModelChannel move{.node = 0, .path = ModelChannelPath::Translation};
            ModelChannel rotate{.node = 0, .path = ModelChannelPath::Rotation};
            ModelChannel grow{.node = 0, .path = ModelChannelPath::Scale};
            for (uint32_t i = 0; i < keys; ++i) {
                const float time = static_cast<float>(i) / static_cast<float>(keys - 1);
                const Vec3 at = from + (to - from) * time;
                move.times.push_back(time);
                move.values.push_back({at.x, at.y, at.z, 0.0f});
                rotate.times.push_back(time);
                rotate.values.push_back(turn);
                grow.times.push_back(time);
                grow.values.push_back({scale, scale, scale, 0.0f});
            }
            return ModelClip{.name = "clip"_intern, .duration = 1.0f, .channels = {std::move(move), std::move(rotate), std::move(grow)}};
        }

        /// A clip that moves node 0 to each of @p at in turn, the keys evenly apart over one second
        ModelClip Route(const Vector<Vec3>& at) {
            ModelChannel move{.node = 0, .path = ModelChannelPath::Translation};
            for (size_t i = 0; i < at.size(); ++i) {
                move.times.push_back(static_cast<float>(i) / static_cast<float>(at.size() - 1));
                move.values.push_back({at[i].x, at[i].y, at[i].z, 0.0f});
            }
            return ModelClip{.name = "clip"_intern, .duration = 1.0f, .channels = {std::move(move)}};
        }

        /// OneTriangle(true) with so many more nodes that kMaxAnimatedSkinBoundsWork pays for a few hundred moments
        ModelData CostlyTriangle() {
            ModelData model = OneTriangle(true);
            model.nodes.resize(10000);
            return model;
        }

        /// The box of the one triangle of OneTriangle(true) in @p pose
        ModelBounds TriangleBox(const ModelData& model, const ModelPose& pose) {
            Vector<Mat4> world;
            ComputeWorldMatrices(model, pose, world);
            Vector<Vector<Mat4>> palettes(1);
            ComputeSkinPalette(model.skins.front(), {world.data(), world.size()}, palettes.front());
            return Require(ComputePosedBounds(model, ComputeMeshBounds(model), {world.data(), world.size()}, {palettes.data(), palettes.size()}));
        }

    }  // namespace

    TEST(ModelSkinBoundsTest, EveryPoseOfEveryClipOfTheCrowdFigureLiesInsideTheBox) {
        const ModelData model = Figure();
        ASSERT_FALSE(model.clips.empty());
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));

        ModelPose pose;
        for (const ModelClip& clip : model.clips) {
            for (uint32_t i = 0; i < kMomentsPerClip; ++i) {
                ResetToRest(model, pose);
                SampleClip(clip, clip.duration * static_cast<float>(i) / static_cast<float>(kMomentsPerClip - 1), pose);
                ExpectInside(PosedBox(model, pose), box, clip.name.ToStringView());
            }
        }
    }

    TEST(ModelSkinBoundsTest, TheCrowdsWaveOverAWalkStaysInsideTheBox) {
        // What the stress crowd plays: a walk, and over the upper body the wave of a layer, out of step with it
        const ModelData model = Figure();
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));
        ModelAnimator animator(model);
        animator.Play(0, ModelPlayback{.clip = Require(FindClip(model, "walk"_intern))});
        const uint32_t upper = animator.AddLayer();
        const PoolString spine = "spine"_intern;
        animator.SetLayerMask(upper, {&spine, 1});
        animator.Play(upper, ModelPlayback{.clip = Require(FindClip(model, "wave"_intern)), .speed = 0.7f});

        ModelPose pose;
        for (uint32_t frame = 0; frame < kFramesOfALayeredRun; ++frame) {
            animator.Advance(kStep);
            animator.Evaluate(pose);
            ExpectInside(PosedBox(model, pose), box, "walk with a wave");
        }
    }

    TEST(ModelSkinBoundsTest, APoseThatRootMotionHoldsStaysInsideTheBox) {
        // Turned half about Z, three times as big and far along X: held at X 0, the triangle reaches past the rest pose by more than the margin
        ModelData model = OneTriangle(true);
        model.clips.push_back(Clip(2, {10.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, 3.0f));
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));
        ModelAnimator animator(model);
        animator.SetRootMotion(FindRootJoint(model));
        animator.Play(0, ModelPlayback{.clip = 0});

        ModelPose pose;
        for (uint32_t frame = 0; frame < kFramesOfALayeredRun / 10; ++frame) {
            static_cast<void>(animator.Advance(kStep));
            animator.Evaluate(pose);
            ExpectInside(TriangleBox(model, pose), box, "held by root motion");
        }
    }

    TEST(ModelSkinBoundsTest, AClipWithMoreKeysThanAreSampledStillHasItsWholeSpanInTheBox) {
        ModelData model = OneTriangle(true);
        model.clips.push_back(Clip(kMaxAnimatedSkinBoundsMoments * 8, {}, {5.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 1.0f));
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));
        ModelPose pose;
        for (const float time : {0.0f, 0.5f, 1.0f}) {
            ResetToRest(model, pose);
            SampleClip(model.clips.front(), time, pose);
            ExpectInside(TriangleBox(model, pose), box, "a moment of the long clip");
        }
    }

    TEST(ModelSkinBoundsTest, ClipsOverTheTotalBudgetStillHaveTheirFirstAndLastKeyInTheBox) {
        constexpr uint32_t kClips = 8;
        constexpr uint32_t kKeys = 256;
        constexpr float kSpike = 1000.0f;
        ModelData model = CostlyTriangle();
        for (uint32_t clip = 0; clip < kClips; ++clip) {
            const float reach = static_cast<float>(clip + 1);
            Vector<Vec3> at(kKeys);
            at.front() = {0.0f, reach, 0.0f};
            at.back() = {reach, 0.0f, 0.0f};
            // A key that only the full sampling would see
            at[1] = {0.0f, 0.0f, kSpike};
            model.clips.push_back(Route(at));
        }
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));

        ModelPose pose;
        for (const ModelClip& clip : model.clips) {
            for (const float time : {0.0f, 1.0f}) {
                ResetToRest(model, pose);
                SampleClip(clip, time, pose);
                ExpectInside(TriangleBox(model, pose), box, "an end of a clip");
            }
        }
        EXPECT_LT(box.max.z, kSpike / 2.0f);
    }

    TEST(ModelSkinBoundsTest, ClipsPastASpentBudgetAreNotSampled) {
        constexpr uint32_t kClips = 300;
        constexpr float kFar = 1000.0f;
        ModelData model = CostlyTriangle();
        for (uint32_t clip = 0; clip + 1 < kClips; ++clip) {
            model.clips.push_back(Route({{}, {0.0f, 2.0f, 0.0f}}));
        }
        model.clips.push_back(Route({{}, {0.0f, kFar, 0.0f}}));
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));
        EXPECT_GE(box.max.y, 3.0f);
        EXPECT_LT(box.max.y, kFar / 2.0f);
    }

    TEST(ModelSkinBoundsTest, OnlyAModelWithASkinnedMeshHasOne) {
        const ModelData rigid = OneTriangle(false);
        EXPECT_FALSE(ComputeAnimatedSkinBounds(rigid, ComputeMeshBounds(rigid)).has_value());
        const ModelData skinned = OneTriangle(true);
        const ModelBounds box = Require(ComputeAnimatedSkinBounds(skinned, ComputeMeshBounds(skinned)));
        ExpectInside(ModelBounds{{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}}, box, "the triangle at rest");
    }

    TEST(ModelSkinBoundsTest, SkinnedInstancesTakeTheBoxUnlessTheExactOneIsAskedFor) {
        ModelData model = OneTriangle(true);
        // The same mesh again on a node without a skin: drawn rigid, by its own box
        ModelNode rigid;
        rigid.mesh = 0u;
        model.nodes.push_back(std::move(rigid));
        RecordingRenderer renderer;
        renderer.SetGpuDevice(New<RecordingGpuDevice>());
        const IntrusivePtr<ModelRenderData> data = Require(ModelRenderData::Create(renderer, model));
        const Optional<Aabb>& box = data->GetSkinBounds();
        ASSERT_TRUE(box.has_value());

        const Vector<Mat4> world(model.nodes.size(), Mat4::Identity());
        const Vector<Vector<Mat4>> palettes{{Mat4::Identity()}};
        Vector<MeshInstance> instances;
        data->AppendInstances(model, {world.data(), world.size()}, {palettes.data(), palettes.size()}, Mat4::Identity(), instances);
        ASSERT_EQ(instances.size(), 2u);
        ASSERT_FALSE(At(instances, 0).joints.empty());
        ASSERT_TRUE(At(instances, 0).bounds.has_value());
        EXPECT_EQ(At(instances, 0).bounds->min, box->min);
        EXPECT_EQ(At(instances, 0).bounds->max, box->max);
        EXPECT_FALSE(At(instances, 1).bounds.has_value()) << "a rigid mesh has a box of its own that costs nothing";

        instances.clear();
        data->AppendInstances(model, {world.data(), world.size()}, {palettes.data(), palettes.size()}, Mat4::Identity(), instances, nullptr, true);
        ASSERT_EQ(instances.size(), 2u);
        EXPECT_FALSE(At(instances, 0).bounds.has_value());
    }

}  // namespace BECore::Tests
