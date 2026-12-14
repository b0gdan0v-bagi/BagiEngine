#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/SkeletonTest/SkeletonImportExpected.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

// The expected files the glTF importer wrote, against the same `.glb` read and posed by the engine's model code, which shares nothing with
// the importer. A vertex of the model lands at (x, -y) times the importer's scale.

namespace BECore::Tests {

    namespace {

        constexpr float kScale = 100.0f;
        /// The importer writes four decimals, and the model code computes in single precision
        constexpr float kPoseTolerance = 1e-2f;
        /// At a key of the source: the importer drops the keys a line nearly gives, and what it leaves out adds up along a chain of bones
        constexpr float kKeyTolerance = 0.05f;
        /// Between them, where a curve that no engine curve holds is baked into lines
        constexpr float kBakedTolerance = 0.2f;
        constexpr float kSamplesPerSecond = 100.0f;

        ModelData ReadModel(const char* file) {
            const Vector<uint8_t> bytes = ReadFileBytes(SkeletonToolTests() / "fixtures" / file);
            return Require(ImportGlb({bytes.data(), bytes.size()}));
        }

        /// The vertices of the first primitive of the node @p name with the nodes at @p world, in the space of the skeleton
        Vector<Vec2> ModelVertices(const ModelData& model, const Vector<Mat4>& world, PoolString name) {
            const uint32_t index = Require(FindNode(model, name));
            const ModelNode& node = At(model.nodes, index);
            const ModelPrimitive& primitive = At(At(model.meshes, Require(node.mesh)).primitives, 0);
            Vector<Mat4> palette;
            if (node.skin) {
                ComputeSkinPalette(At(model.skins, *node.skin), {world.data(), world.size()}, palette);
            }
            Vector<Vec2> vertices;
            for (size_t i = 0; i < primitive.mesh.vertices.size(); ++i) {
                const Vec3& position = primitive.mesh.vertices[i].position;
                Vec3 point;
                if (node.skin) {
                    const ModelSkinInfluence& influence = At(primitive.influences, i);
                    for (size_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
                        point = point + At(palette, influence.joints[slot]).TransformPoint(position) * influence.weights[slot];
                    }
                } else {
                    point = At(world, index).TransformPoint(position);
                }
                vertices.push_back({point.x * kScale, -point.y * kScale});
            }
            return vertices;
        }

        void ExpectSame(const Vector<Vec2>& actual, const Vector<Vec2>& expected, float tolerance = kPoseTolerance) {
            ASSERT_EQ(actual.size(), expected.size());
            for (size_t i = 0; i < actual.size(); ++i) {
                EXPECT_NEAR(actual[i].x, expected[i].x, tolerance) << "vertex " << i;
                EXPECT_NEAR(actual[i].y, expected[i].y, tolerance) << "vertex " << i;
            }
        }

        /// The vertices of what @p slotName shows in the pose @p pose of @p data
        Vector<Vec2> PosedVertices(const SkeletonData& data, const SkeletonPose& pose, PoolString slotName) {
            const uint32_t slot = Require(data.FindSlot(slotName));
            const SkeletonAttachment* attachment = ResolveAttachment(data, {}, slot, data.slots[slot].attachment);
            if (attachment == nullptr) {
                ADD_FAILURE() << "the slot " << slotName.CStr() << " shows nothing";
                return {};
            }
            Vector<Vec2> vertices(GetAttachmentVertexCount(*attachment));
            EXPECT_TRUE(ComputeAttachmentVertices(data, pose, slot, *attachment, {vertices.data(), vertices.size()}));
            return vertices;
        }

        bool IsKeyOf(const ModelClip& clip, float time) {
            return eastl::any_of(clip.channels.begin(), clip.channels.end(),
                                 [time](const ModelChannel& channel) { return eastl::find(channel.times.begin(), channel.times.end(), time) != channel.times.end(); });
        }

    }  // namespace

    TEST(SkeletonGltfImportTest, TheSetupVerticesAreThoseOfTheModelAtRest) {
        const SkeletonData data = ReadExpected("gltf_rig.skeleton.xml");
        const ModelData model = ReadModel("gltf_rig.glb");
        ModelPose pose;
        ResetToRest(model, pose);
        Vector<Mat4> world;
        ComputeWorldMatrices(model, pose, world);

        // A skinned mesh and two parented to bones
        const PoolString parts[] = {"body"_intern, "hand"_intern, "badge"_intern};
        for (const PoolString name : parts) {
            SCOPED_TRACE(name.CStr());
            ExpectSame(SetupVertices(data, name), ModelVertices(model, world, name));
        }
        // An alternative of a slot whose bone is not the one it hangs from
        ExpectSame(SetupVertices(data, "hand"_intern, {}, "fist"_intern), ModelVertices(model, world, "fist"_intern));
    }

    TEST(SkeletonGltfImportTest, TheSlotsAreBackToFrontAndASkinOverridesTheDefaultOne) {
        const SkeletonData data = ReadExpected("gltf_rig.skeleton.xml");
        ASSERT_EQ(data.slots.size(), 3u);
        EXPECT_EQ(data.slots[0].name, "badge"_intern);
        EXPECT_EQ(data.slots[1].name, "body"_intern);
        EXPECT_EQ(data.slots[2].name, "hand"_intern);

        const Optional<uint32_t> red = data.FindSkin("red"_intern);
        ASSERT_TRUE(red);
        const uint32_t skins[] = {*red};
        const SkeletonAttachment* plain = ResolveAttachment(data, {}, 1, "body"_intern);
        const SkeletonAttachment* variant = ResolveAttachment(data, {skins, 1}, 1, "body"_intern);
        ASSERT_NE(plain, nullptr);
        ASSERT_NE(variant, nullptr);
        EXPECT_EQ(plain->sprite, "body"_intern);
        EXPECT_EQ(variant->sprite, "body_red"_intern);
    }

    TEST(SkeletonGltfImportTest, TheClipsPoseTheSkeletonAsTheModelPosesItself) {
        const SkeletonData data = ReadExpected("gltf_clips.skeleton.xml");
        const ModelData model = ReadModel("gltf_clips.glb");
        ASSERT_EQ(data.clips.size(), model.clips.size());
        const PoolString parts[] = {"body"_intern, "on_root"_intern, "on_arm"_intern, "on_hand"_intern};

        for (const ModelClip& clip : model.clips) {
            SCOPED_TRACE(clip.name.CStr());
            const uint32_t steps = static_cast<uint32_t>(clip.duration * kSamplesPerSecond);
            for (uint32_t step = 0; step <= steps; ++step) {
                const float time = static_cast<float>(step) / kSamplesPerSecond;
                SCOPED_TRACE(time);
                ModelPose modelPose;
                ResetToRest(model, modelPose);
                SampleClip(clip, time, modelPose);
                Vector<Mat4> world;
                ComputeWorldMatrices(model, modelPose, world);
                SkeletonPose pose = Sampled(data, clip.name, time);
                pose.ComputeWorld();

                const float tolerance = IsKeyOf(clip, time) ? kKeyTolerance : kBakedTolerance;
                for (const PoolString name : parts) {
                    SCOPED_TRACE(name.CStr());
                    ExpectSame(PosedVertices(data, pose, name), ModelVertices(model, world, name), tolerance);
                }
            }
        }
    }

    TEST(SkeletonGltfImportTest, TheEventsOfAnAnimationArrive) {
        const SkeletonData data = ReadExpected("gltf_clips.skeleton.xml");
        const SkeletonClip& move = data.clips[Require(data.FindClip("move"_intern))];
        ASSERT_EQ(move.events.size(), 2u);
        EXPECT_EQ(move.events[0].name, "step"_intern);
        EXPECT_EQ(move.events[0].time, 0.5f);
        EXPECT_EQ(move.events[0].intValue, 3);
        EXPECT_EQ(move.events[0].floatValue, 0.25f);
        EXPECT_EQ(StringView(move.events[0].stringValue), "left");
        EXPECT_EQ(move.events[1].time, 1.5f);

        // An animation without a name, its events written as a text
        const SkeletonClip& unnamed = data.clips[Require(data.FindClip("clip1"_intern))];
        ASSERT_EQ(unnamed.events.size(), 1u);
        EXPECT_EQ(unnamed.events[0].name, "wave"_intern);
        EXPECT_EQ(unnamed.events[0].time, 0.25f);
    }

}  // namespace BECore::Tests
