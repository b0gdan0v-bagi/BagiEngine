// Collision parts of a model (nodes named `UCX_...`): what is read of a file and what never sees them

#include <BECore/Model/GltfCollision.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Model/ModelPose.h>
#include <Common/GlbBuilder.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// How far the triangles of meshes 0 and 1 reach from their node
        constexpr float kDrawnSide = 1.0f;
        constexpr float kPartSide = 10.0f;

        /// The file of the two triangles and the nodes @p nodes (`{...},{...}`)
        std::expected<ModelData, String> ImportNodes(StringView nodes, StringView members = {}) {
            GlbBuilder builder;
            String meshes;
            for (const float side : {kDrawnSide, kPartSide}) {
                const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, side, 0.0f, 0.0f, 0.0f, side, 0.0f});
                AppendFormat(meshes, R"({}{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}})", meshes.empty() ? "" : ",", positions);
            }
            String json = Format(R"("meshes":[{}],"nodes":[{}])", meshes, nodes);
            if (!members.empty()) {
                json += ",";
                json.append(members.data(), members.size());
            }
            const Vector<uint8_t> file = builder.Build(json);
            return ImportGlb({file.data(), file.size()});
        }

        String Parts(uint32_t count) {
            String nodes;
            for (uint32_t i = 0; i < count; ++i) {
                AppendFormat(nodes, R"({}{{"name":"UCX_{}","mesh":1}})", nodes.empty() ? "" : ",", i);
            }
            return nodes;
        }

    }  // namespace

    TEST(ModelCollisionTest, ANodeNamedAsAPartKeepsItsMeshForCollisionAloneAndIsNotPartOfThePicture) {
        const ModelData model = Require(ImportNodes(R"({"name":"Body","mesh":0},{"name":"UCX_Body","mesh":1},{"name":"UCX_Empty"},{"name":"BodyUCX_","mesh":0})"));

        const ModelNode& body = At(model.nodes, 0);
        EXPECT_TRUE(body.mesh == Optional<uint32_t>(0u) && !body.collision);
        const ModelNode& part = At(model.nodes, 1);
        EXPECT_TRUE(part.collision == Optional<uint32_t>(1u) && !part.mesh);
        EXPECT_FALSE(At(model.nodes, 2).collision);
        EXPECT_FALSE(At(model.nodes, 3).collision) << "the name has to start with the prefix";

        ModelPose pose;
        ResetToRest(model, pose);
        Vector<Mat4> world;
        ComputeWorldMatrices(model, pose, world);
        const ModelMeshBounds bounds = ComputeMeshBounds(model);
        const ModelBounds posed = Require(ComputePosedBounds(model, bounds, {world.data(), world.size()}, {}));
        EXPECT_EQ(posed.max.x, kDrawnSide);
        EXPECT_EQ(posed.max.y, kDrawnSide);
    }

    TEST(ModelCollisionTest, APartHasNoSkinAndNoLevelsOfDetail) {
        const ModelData skinned = Require(ImportNodes(R"({"name":"UCX_A","mesh":1,"skin":0},{})", R"("skins":[{"joints":[1]}])"));
        EXPECT_TRUE(At(skinned.nodes, 0).collision && !At(skinned.nodes, 0).skin);

        const ModelData levelled = Require(ImportNodes(R"({"name":"UCX_A","mesh":1,"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":0})"));
        EXPECT_TRUE(At(levelled.nodes, 0).collision && !At(levelled.nodes, 0).lod);
        EXPECT_TRUE(At(levelled.nodes, 1).isLowerLevel) << "and its level stays hidden";
    }

    TEST(ModelCollisionTest, ALevelOfDetailIsNoPartWhateverItsName) {
        const ModelData model = Require(ImportNodes(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}}},{"name":"UCX_Far","mesh":1})"));

        const ModelNode& level = At(model.nodes, 1);
        EXPECT_TRUE(level.mesh && !level.collision);
    }

    TEST(ModelCollisionTest, AFileWithMorePartsThanTheLimitIsRefused) {
        EXPECT_TRUE(ImportNodes(Parts(kMaxCollisionParts)).has_value());

        const std::expected<ModelData, String> model = ImportNodes(Parts(kMaxCollisionParts + 1));
        ASSERT_FALSE(model.has_value());
        EXPECT_TRUE(Contains(model.error(), "collision parts")) << model.error().c_str();
    }

}  // namespace BECore::Tests
