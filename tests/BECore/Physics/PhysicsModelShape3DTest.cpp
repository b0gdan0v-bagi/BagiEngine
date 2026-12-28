// The geometry of a model at rest and the cache that cooks it into Jolt shapes: no scene, no world.

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
// clang-format on
#include <BECore/Model/GltfImport.h>
#include <BECore/PoolString/PoolString.h>
#include <Common/GlbBuilder.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <Physics/Jolt/ModelShapeCache3D.h>
#include <Physics/Jolt/ModelShapeSource3D.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kHalfRoot = 0.70710678f;
        constexpr float kBoundsTolerance = 1.0e-4f;
        constexpr uint32_t kBoxTriangles = 12;

        /// The eight corners of a cube of side 1 about the origin
        constexpr float kCorners[] = {-0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f};
        /// Counter-clockwise seen from outside
        constexpr uint16_t kBoxIndices[] = {0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2};

        ModelPrimitive PrimitiveOf(Span<const Vec3> positions, Span<const uint32_t> indices) {
            ModelPrimitive primitive;
            for (const Vec3& position : positions) {
                Vertex3D vertex;
                vertex.position = position;
                primitive.mesh.vertices.push_back(vertex);
            }
            primitive.mesh.indices.assign(indices.begin(), indices.end());
            return primitive;
        }

        ModelNode NodeOf(Optional<uint32_t> parent, Optional<uint32_t> mesh = {}) {
            ModelNode node;
            node.parent = parent;
            node.mesh = mesh;
            return node;
        }

        IntrusivePtr<ModelResource> ResourceOf(ModelData data) {
            return ModelResource::Create("test/model.glb"_intern, std::move(data));
        }

        /// A model with the unit cube, read through the importer from a file
        IntrusivePtr<ModelResource> BoxModel() {
            GlbBuilder builder;
            const uint32_t positions = builder.Accessor<float>("VEC3", Span<const float>(kCorners));
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", Span<const uint16_t>(kBoxIndices));
            const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", positions, indices));
            return ResourceOf(Require(ImportGlb({file.data(), file.size()})));
        }

        /// One triangle: flat, so a hull of it has no volume
        IntrusivePtr<ModelResource> TriangleModel() {
            constexpr Vec3 kPositions[] = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
            constexpr uint32_t kIndices[] = {0, 1, 2};
            ModelData data;
            ModelMesh mesh;
            mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
            data.meshes.push_back(std::move(mesh));
            data.nodes.push_back(NodeOf({}, 0));
            return ResourceOf(std::move(data));
        }

        /// One mesh of @p vertices vertices and @p indices indices that @p nodes nodes name, each as @p node
        IntrusivePtr<ModelResource> RepeatedModel(size_t vertices, size_t indices, size_t nodes, const ModelNode& node) {
            ModelData data;
            ModelPrimitive primitive;
            primitive.mesh.vertices.resize(vertices);
            primitive.mesh.indices.resize(indices);
            data.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
            data.nodes.resize(nodes, node);
            return ResourceOf(std::move(data));
        }

        bool SameBits(const JPH::Float3& left, const JPH::Float3& right) {
            return std::memcmp(&left, &right, sizeof(JPH::Float3)) == 0;
        }

        JPH::Float3 Stored(const JPH::Vec3& value) {
            JPH::Float3 stored;
            value.StoreFloat3(&stored);
            return stored;
        }

        class PhysicsModelShape3DTest : public ::testing::Test {
        protected:
            /// The shape of a cook that must work; a refusal fails the case with its message
            JPH::Ref<JPH::Shape> Cooked(const IntrusivePtr<ModelResource>& model, ModelShapeKind3D kind, float metresPerUnit) {
                const ModelShapeCache3D::Result result = cache.Find(model, kind, metresPerUnit);
                if (!result.has_value()) {
                    ADD_FAILURE() << result.error().c_str();
                    return {};
                }
                return *result;
            }

            ModelShapeCache3D cache;
        };

    }  // namespace

    TEST_F(PhysicsModelShape3DTest, ALowerLevelOfDetailIsNotPartOfTheGeometry) {
        constexpr Vec3 kPositions[] = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
        constexpr uint32_t kIndices[] = {0, 1, 2};
        ModelData data;
        ModelMesh mesh;
        mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
        data.meshes.push_back(std::move(mesh));
        data.nodes.push_back(NodeOf({}, 0));
        data.nodes.push_back(NodeOf({}, 0));
        data.nodes[1].isLowerLevel = true;

        Vector<JPH::Float3> points;
        AppendModelPoints3D(data, points);
        ModelTriangles3D triangles;
        AppendModelTriangles3D(data, triangles);

        EXPECT_EQ(points.size(), 3u);
        EXPECT_EQ(triangles.indices.size(), 3u);
    }

    TEST_F(PhysicsModelShape3DTest, ANodePlacesItsVerticesByTheRestTransformsOfItsParentsComposedInJoltsMath) {
        constexpr Vec3 kPositions[] = {{1.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}, {0.0f, 0.0f, 3.0f}};
        constexpr uint32_t kIndices[] = {0, 1, 2};
        ModelData data;
        ModelMesh mesh;
        mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
        data.meshes.push_back(std::move(mesh));
        data.nodes.push_back(NodeOf({}));
        data.nodes[0].rest.translation = {1.0f, 2.0f, 3.0f};
        data.nodes.push_back(NodeOf(0u, 0u));
        data.nodes[1].rest.rotation = {0.0f, kHalfRoot, 0.0f, kHalfRoot};
        data.nodes[1].rest.scale = {2.0f, 2.0f, 2.0f};

        Vector<JPH::Float3> points;
        AppendModelPoints3D(data, points);

        const JPH::Mat44 parent = JPH::Mat44::sTranslation(JPH::Vec3(1.0f, 2.0f, 3.0f));
        const JPH::Mat44 child = JPH::Mat44::sRotationTranslation(JPH::Quat(0.0f, kHalfRoot, 0.0f, kHalfRoot).Normalized(), JPH::Vec3::sZero()) * JPH::Mat44::sScale(2.0f);
        ASSERT_EQ(points.size(), 3u);
        for (size_t index = 0; index < points.size(); ++index) {
            const JPH::Vec3 source(kPositions[index].x, kPositions[index].y, kPositions[index].z);
            EXPECT_TRUE(SameBits(points[index], Stored(parent * child * source))) << index;
        }
    }

    TEST_F(PhysicsModelShape3DTest, ANodeWithAMatrixTakesItAsGiven) {
        constexpr Vec3 kPositions[] = {{1.0f, 1.0f, 1.0f}};
        ModelData data;
        ModelMesh mesh;
        mesh.primitives.push_back(PrimitiveOf(kPositions, {}));
        data.meshes.push_back(std::move(mesh));
        data.nodes.push_back(NodeOf({}, 0));
        data.nodes[0].matrix = Mat4::Translation({10.0f, 0.0f, 0.0f}) * Mat4::Scale({2.0f, 3.0f, 4.0f});
        data.nodes[0].rest.translation = {100.0f, 100.0f, 100.0f};

        Vector<JPH::Float3> points;
        AppendModelPoints3D(data, points);

        ASSERT_EQ(points.size(), 1u);
        EXPECT_TRUE(SameBits(points[0], JPH::Float3(12.0f, 3.0f, 4.0f)));
    }

    TEST_F(PhysicsModelShape3DTest, ASkinnedNodeKeepsItsVerticesAsStoredAndAMeshNoNodeCarriesAddsNothing) {
        constexpr Vec3 kPositions[] = {{1.0f, 2.0f, 3.0f}};
        ModelData data;
        for (int copies = 0; copies < 2; ++copies) {
            ModelMesh mesh;
            mesh.primitives.push_back(PrimitiveOf(kPositions, {}));
            data.meshes.push_back(std::move(mesh));
        }
        data.nodes.push_back(NodeOf({}));
        data.nodes[0].rest.translation = {50.0f, 0.0f, 0.0f};
        data.nodes.push_back(NodeOf(0u, 0u));
        data.nodes[1].skin = 0u;
        // The second mesh has no node

        Vector<JPH::Float3> points;
        AppendModelPoints3D(data, points);

        ASSERT_EQ(points.size(), 1u);
        EXPECT_TRUE(SameBits(points[0], JPH::Float3(1.0f, 2.0f, 3.0f)));
    }

    TEST_F(PhysicsModelShape3DTest, TheIndicesOfASecondPrimitiveAreMovedByTheVerticesBeforeIt) {
        constexpr Vec3 kPositions[] = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
        constexpr uint32_t kIndices[] = {0, 1, 2};
        ModelData data;
        ModelMesh mesh;
        mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
        mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
        data.meshes.push_back(std::move(mesh));
        data.nodes.push_back(NodeOf({}, 0));

        ModelTriangles3D triangles;
        AppendModelTriangles3D(data, triangles);

        EXPECT_EQ(triangles.vertices.size(), 6u);
        EXPECT_EQ(triangles.indices, (Vector<uint32_t>{0, 1, 2, 3, 4, 5}));
    }

    TEST_F(PhysicsModelShape3DTest, ANodeThatMirrorsTurnsItsTrianglesRound) {
        constexpr Vec3 kPositions[] = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
        constexpr uint32_t kIndices[] = {0, 1, 2};
        ModelData data;
        ModelMesh mesh;
        mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
        data.meshes.push_back(std::move(mesh));
        data.nodes.push_back(NodeOf({}, 0));
        data.nodes[0].rest.scale = {-1.0f, 1.0f, 1.0f};

        ModelTriangles3D triangles;
        AppendModelTriangles3D(data, triangles);

        EXPECT_EQ(triangles.indices, (Vector<uint32_t>{0, 2, 1}));
    }

    TEST_F(PhysicsModelShape3DTest, TheHullOfAUnitBoxHasTheBoundsOfTheBoxAndScalingDoublesThem) {
        const IntrusivePtr<ModelResource> model = BoxModel();

        const JPH::Ref<JPH::Shape> unit = Cooked(model, ModelShapeKind3D::Hull, 1.0f);
        ASSERT_NE(unit.GetPtr(), nullptr);
        const JPH::Ref<JPH::Shape> doubled = Cooked(model, ModelShapeKind3D::Hull, 2.0f);
        ASSERT_NE(doubled.GetPtr(), nullptr);

        EXPECT_EQ(unit->GetSubType(), JPH::EShapeSubType::ConvexHull);
        EXPECT_NEAR(unit->GetLocalBounds().GetExtent().GetX(), 0.5f, kBoundsTolerance);
        EXPECT_NEAR(unit->GetLocalBounds().GetExtent().GetY(), 0.5f, kBoundsTolerance);
        EXPECT_NEAR(unit->GetLocalBounds().GetCenter().Length(), 0.0f, kBoundsTolerance);
        EXPECT_NEAR(doubled->GetLocalBounds().GetExtent().GetZ(), 1.0f, kBoundsTolerance);
        EXPECT_EQ(cache.GetCookCount(), 2u) << "the scale is part of the key";
    }

    TEST_F(PhysicsModelShape3DTest, TheMeshOfAUnitBoxHasItsTwelveTriangles) {
        const JPH::Ref<JPH::Shape> mesh = Cooked(BoxModel(), ModelShapeKind3D::Mesh, 1.0f);
        ASSERT_NE(mesh.GetPtr(), nullptr);

        EXPECT_EQ(mesh->GetSubType(), JPH::EShapeSubType::Mesh);
        EXPECT_EQ(mesh->GetStats().mNumTriangles, kBoxTriangles);
        EXPECT_NEAR(mesh->GetLocalBounds().GetExtent().GetX(), 0.5f, kBoundsTolerance);
    }

    TEST_F(PhysicsModelShape3DTest, AFlatModelHasNoHullAndSaysWhyButIsAMesh) {
        const IntrusivePtr<ModelResource> model = TriangleModel();

        const ModelShapeCache3D::Result hull = cache.Find(model, ModelShapeKind3D::Hull, 1.0f);
        const ModelShapeCache3D::Result mesh = cache.Find(model, ModelShapeKind3D::Mesh, 1.0f);

        ASSERT_FALSE(hull.has_value());
        EXPECT_TRUE(Contains(hull.error(), "no volume")) << hull.error().c_str();
        ASSERT_TRUE(mesh.has_value()) << mesh.error().c_str();
        EXPECT_EQ((*mesh)->GetStats().mNumTriangles, 1u);
    }

    TEST_F(PhysicsModelShape3DTest, AModelWithNothingToBuildFromSaysSo) {
        ModelData data;
        data.nodes.push_back(NodeOf({}));
        const IntrusivePtr<ModelResource> empty = ResourceOf(std::move(data));

        const ModelShapeCache3D::Result hull = cache.Find(empty, ModelShapeKind3D::Hull, 1.0f);
        const ModelShapeCache3D::Result mesh = cache.Find(empty, ModelShapeKind3D::Mesh, 1.0f);
        const ModelShapeCache3D::Result none = cache.Find({}, ModelShapeKind3D::Mesh, 1.0f);

        ASSERT_FALSE(hull.has_value());
        EXPECT_TRUE(Contains(hull.error(), "no vertices")) << hull.error().c_str();
        ASSERT_FALSE(mesh.has_value());
        EXPECT_TRUE(Contains(mesh.error(), "no triangles")) << mesh.error().c_str();
        ASSERT_FALSE(none.has_value());
        EXPECT_TRUE(Contains(none.error(), "no model")) << none.error().c_str();
    }

    TEST_F(PhysicsModelShape3DTest, AModelThatPlacesMoreThanTheLimitGivesNoShape) {
        constexpr size_t kNodes = 1025;
        constexpr size_t kPerNode = kMaxPlacedVertices / (kNodes - 1);
        constexpr size_t kIndicesPerNode = kMaxPlacedIndices / (kNodes - 1);
        ModelNode drawn = NodeOf({}, 0u);
        ModelNode part = NodeOf({});
        part.collision = 0u;
        const IntrusivePtr<ModelResource> vertices = RepeatedModel(kPerNode, 3, kNodes, drawn);
        const IntrusivePtr<ModelResource> indices = RepeatedModel(3, kIndicesPerNode, kNodes, drawn);
        const IntrusivePtr<ModelResource> parts = RepeatedModel(kPerNode, 3, kNodes, part);

        const Pair<IntrusivePtr<ModelResource>, ModelShapeKind3D> cases[] = {
            {vertices, ModelShapeKind3D::Mesh}, {vertices, ModelShapeKind3D::Hull}, {indices, ModelShapeKind3D::Mesh}, {parts, ModelShapeKind3D::Hull}};
        for (const auto& [model, kind] : cases) {
            const ModelShapeCache3D::Result result = cache.Find(model, kind, 1.0f);
            ASSERT_FALSE(result.has_value());
            EXPECT_TRUE(Contains(result.error(), "places more than")) << result.error().c_str();
        }
    }

    TEST_F(PhysicsModelShape3DTest, AVertexThatIsNotANumberOrFarAwayGivesNoShape) {
        constexpr Vec3 kPositions[] = {{0.0f, 0.0f, 0.0f}, {1.0e9f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
        constexpr uint32_t kIndices[] = {0, 1, 2};
        ModelData data;
        ModelMesh mesh;
        mesh.primitives.push_back(PrimitiveOf(kPositions, kIndices));
        data.meshes.push_back(std::move(mesh));
        data.nodes.push_back(NodeOf({}, 0));
        const IntrusivePtr<ModelResource> model = ResourceOf(std::move(data));

        const ModelShapeCache3D::Result hull = cache.Find(model, ModelShapeKind3D::Hull, 1.0f);
        const ModelShapeCache3D::Result meshOfFar = cache.Find(model, ModelShapeKind3D::Mesh, 1.0f);

        ASSERT_FALSE(hull.has_value());
        EXPECT_TRUE(Contains(hull.error(), "farther")) << hull.error().c_str();
        EXPECT_FALSE(meshOfFar.has_value());
    }

    TEST_F(PhysicsModelShape3DTest, TwoRestoresOfAKeyCookOnceAndAreTwoShapesEachWithItsOwnUserData) {
        const IntrusivePtr<ModelResource> model = BoxModel();
        constexpr uint64_t kFirst = 11;
        constexpr uint64_t kSecond = 22;

        for (const ModelShapeKind3D kind : {ModelShapeKind3D::Hull, ModelShapeKind3D::Mesh}) {
            const uint32_t before = cache.GetCookCount();
            const JPH::Ref<JPH::Shape> first = Cooked(model, kind, 1.0f);
            ASSERT_NE(first.GetPtr(), nullptr);
            const JPH::Ref<JPH::Shape> second = Cooked(model, kind, 1.0f);
            ASSERT_NE(second.GetPtr(), nullptr);
            first->SetUserData(kFirst);
            second->SetUserData(kSecond);

            EXPECT_EQ(cache.GetCookCount(), before + 1) << static_cast<int>(kind);
            EXPECT_NE(first.GetPtr(), second.GetPtr());
            EXPECT_EQ(first->GetSubShapeUserData(JPH::SubShapeID()), kFirst);
            EXPECT_EQ(second->GetSubShapeUserData(JPH::SubShapeID()), kSecond);
        }
    }

    TEST_F(PhysicsModelShape3DTest, AnEntryNobodyAskedForSinceThePruneIsDroppedAndTheModelIsReleased) {
        const IntrusivePtr<ModelResource> model = BoxModel();
        const int32_t alone = model.GetRefCount();
        const JPH::Ref<JPH::Shape> shape = Cooked(model, ModelShapeKind3D::Hull, 1.0f);
        ASSERT_NE(shape.GetPtr(), nullptr);
        EXPECT_GT(model.GetRefCount(), alone) << "the cache holds the model, so its address cannot name another one";

        cache.Prune();
        EXPECT_EQ(cache.GetEntryCount(), 1u) << "it was asked for since the last prune";
        const JPH::Ref<JPH::Shape> again = Cooked(model, ModelShapeKind3D::Hull, 1.0f);
        ASSERT_NE(again.GetPtr(), nullptr);
        cache.Prune();
        EXPECT_EQ(cache.GetEntryCount(), 1u);
        EXPECT_EQ(cache.GetCookCount(), 1u);

        cache.Prune();
        EXPECT_EQ(cache.GetEntryCount(), 0u);
        EXPECT_EQ(model.GetRefCount(), alone);
        EXPECT_EQ(shape->GetSubType(), JPH::EShapeSubType::ConvexHull) << "a shape restored earlier outlives its entry";
    }

}  // namespace BECore::Tests
