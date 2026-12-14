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

        void ExpectSame(const Vector<Vec2>& actual, const Vector<Vec2>& expected) {
            ASSERT_EQ(actual.size(), expected.size());
            for (size_t i = 0; i < actual.size(); ++i) {
                EXPECT_NEAR(actual[i].x, expected[i].x, kPoseTolerance) << "vertex " << i;
                EXPECT_NEAR(actual[i].y, expected[i].y, kPoseTolerance) << "vertex " << i;
            }
        }

    }  // namespace

    TEST(SkeletonGltfImportTest, TheSetupVerticesAreThoseOfTheModelAtRest) {
        const SkeletonData data = ReadExpected("gltf_rig.skeleton.xml");
        const ModelData model = ReadModel("gltf_rig.glb");
        ModelPose pose;
        ResetToRest(model, pose);
        Vector<Mat4> world;
        ComputeWorldMatrices(model, pose, world);

        // A skinned mesh and one parented to a bone
        const PoolString parts[] = {"body"_intern, "hand"_intern};
        for (const PoolString name : parts) {
            SCOPED_TRACE(name.CStr());
            ExpectSame(SetupVertices(data, name), ModelVertices(model, world, name));
        }
    }

}  // namespace BECore::Tests
