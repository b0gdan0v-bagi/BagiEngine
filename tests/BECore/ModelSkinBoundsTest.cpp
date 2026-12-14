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
