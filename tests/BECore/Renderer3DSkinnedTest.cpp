#include <BECore/Math/Frustum.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <algorithm>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputSide = 64;
        constexpr size_t kPoseJoints = 2;

        /// A triangle whose vertices name the joints 0 and 1
        IntrusivePtr<Mesh> MakeSkinnedTriangle(IGpuDevice& device) {
            Vector<SkinnedVertex3D> vertices(3);
            for (SkinnedVertex3D& vertex : vertices) {
                vertex.joints = {0, 1, 0, 0};
                vertex.weights = {0.5f, 0.5f, 0.0f, 0.0f};
            }
            const Array<uint32_t, 3> indices{0, 1, 2};
            return Mesh::CreateSkinned(device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
        }

        /// A pose whose matrices say who they are: joint j of pose p moves by (p, j, 0)
        Vector<Mat4> MakePose(int pose) {
            Vector<Mat4> matrices;
            for (size_t joint = 0; joint < kPoseJoints; ++joint) {
                matrices.push_back(Mat4::Translation(Vec3{static_cast<float>(pose), static_cast<float>(joint), 0.0f}));
            }
            return matrices;
        }

        Vec3 MoveOf(const Mat4& matrix) {
            return (matrix * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).XYZ();
        }

        /// The matrix the shader reads for joint @p joint of the instance @p instance of @p draw
        Mat4 JointOf(const RecordedDraw& draw, uint32_t instance, size_t joint) {
            const size_t offset = (static_cast<size_t>(draw.InstanceAs<InstanceData>(instance).params.x) + joint) * sizeof(Mat4);
            Mat4 matrix;
            if (offset + sizeof(Mat4) <= draw.storageBytes.size()) {
                std::memcpy(&matrix, draw.storageBytes.data() + offset, sizeof(Mat4));
            } else {
                ADD_FAILURE() << "joint " << joint << " of instance " << instance << " is past the block";
            }
            return matrix;
        }

        struct SkinnedFixture {
            SkinnedFixture() : device(New<RecordingGpuDevice>()), body(MakeSkinnedTriangle(*device)), head(MakeSkinnedTriangle(*device)), cube(Mesh::Create(*device, MakeUnitCube())) {
                renderer.width = static_cast<float>(kOutputSide);
                renderer.height = static_cast<float>(kOutputSide);
                renderer.SetGpuDevice(device);
                for (int pose = 0; pose < 3; ++pose) {
                    poses.push_back(MakePose(pose));
                }
            }

            void Add(const IntrusivePtr<Mesh>& mesh, size_t pose, const Material& material = {}) {
                scene.instances.push_back(MeshInstance{mesh.Get(), material, Mat4::Identity(), {poses[pose].data(), poses[pose].size()}});
            }

            std::expected<void, String> Render() {
                return renderer3D.Render(renderer, scene, PassDesc{});
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> body;
            IntrusivePtr<Mesh> head;
            IntrusivePtr<Mesh> cube;
            Vector<Vector<Mat4>> poses;
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DSkinnedTest, AMeshCountsTheJointsItsVerticesNameWhateverTheirWeight) {
        const IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
        Vector<SkinnedVertex3D> vertices(3);
        vertices[1].joints = {0, 0, 0, 5};
        const Array<uint32_t, 3> indices{0, 1, 2};
        const IntrusivePtr<Mesh> mesh = Mesh::CreateSkinned(*device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
        const IntrusivePtr<Mesh> still = Mesh::Create(*device, MakeUnitCube());
        ASSERT_TRUE(mesh && still);
        EXPECT_EQ(mesh->JointCount(), 6u);
        EXPECT_EQ(still->JointCount(), 0u);
    }

    TEST(Renderer3DSkinnedTest, TheBoxOfAPoseHoldsEveryVertexAsTheShaderMovesIt) {
        const IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
        // A bar along X: the root moves one end, the other joint the far end, and the middle is shared
        Vector<SkinnedVertex3D> vertices;
        for (const float x : {0.0f, 0.5f, 1.0f, 1.5f, 2.0f}) {
            for (const float y : {-0.1f, 0.1f}) {
                SkinnedVertex3D vertex;
                vertex.position = {x, y, 0.0f};
                vertex.joints = {0, 1, 2, 0};
                const float far = x * 0.5f;
                vertex.weights = {1.0f - far, far, 0.0f, 0.0f};
                vertices.push_back(vertex);
            }
        }
        const Array<uint32_t, 3> indices{0, 1, 2};
        const IntrusivePtr<Mesh> bar = Mesh::CreateSkinned(*device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
        ASSERT_TRUE(bar);
        // The far half turns up about the middle; the third joint moves no vertex, wherever it is
        const Vec3 middle{1.0f, 0.0f, 0.0f};
        const Array<Mat4, 3> pose{Mat4::Translation({0.0f, -1.0f, 0.0f}), Mat4::Translation(middle) * Mat4::RotationZ(2.0f) * Mat4::Translation(-middle), Mat4::Translation({100.0f, 0.0f, 0.0f})};
        const Mat4 model = Mat4::RotationY(0.7f) * Mat4::Translation({3.0f, 0.0f, 0.0f});
        const Aabb around = Require(WorldBounds(MeshInstance{bar.Get(), Material{}, model, {pose.data(), pose.size()}}));

        constexpr float kSlack = 1e-5f;
        for (const SkinnedVertex3D& vertex : vertices) {
            const Array<float, 4> weights{vertex.weights.x, vertex.weights.y, vertex.weights.z, vertex.weights.w};
            Vec3 skinned;
            for (size_t i = 0; i < weights.size(); ++i) {
                skinned = skinned + (pose[vertex.joints[i]] * Vec4{vertex.position, 1.0f}).XYZ() * weights[i];
            }
            const Vec3 world = model.TransformPoint(skinned);
            EXPECT_TRUE(world.x >= around.min.x - kSlack && world.y >= around.min.y - kSlack && world.z >= around.min.z - kSlack) << vertex.position.x;
            EXPECT_TRUE(world.x <= around.max.x + kSlack && world.y <= around.max.y + kSlack && world.z <= around.max.z + kSlack) << vertex.position.x;
        }
        const Aabb local = Require(bar->GetBounds({pose.data(), pose.size()}));
        EXPECT_LT(local.max.x, 3.0f) << "a joint that moves nothing widens the box";
        EXPECT_FALSE(bar->GetBounds({pose.data(), pose.size() - 1}).has_value());
    }

    TEST(Renderer3DSkinnedTest, ThePoseDecidesWhetherAnInstanceIsDrawnAndACulledOneSendsNoJoints) {
        SkinnedFixture f;
        const Mat4 aside = Mat4::Translation(Vec3{100.0f, 0.0f, 0.0f});
        const Vector<Mat4> back(kPoseJoints, Mat4::Translation(Vec3{-100.0f, 0.0f, 0.0f}));
        f.Add(f.body, 1);
        f.scene.instances.back().model = aside;
        f.Add(f.body, 0);
        ASSERT_TRUE(f.Render().has_value());

        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(f.device->draws[0].instanceCount, 1u);
        EXPECT_EQ(f.device->draws[0].storageBytes.size(), kPoseJoints * sizeof(Mat4));
        EXPECT_EQ(MoveOf(JointOf(f.device->draws[0], 0, 1)), MoveOf(f.poses[0][1]));

        // The same place, in a pose that reaches back into view
        f.scene.instances[0].joints = {back.data(), back.size()};
        ASSERT_TRUE(f.Render().has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[1].instanceCount, 2u);
        EXPECT_EQ(MoveOf(JointOf(f.device->draws[1], 0, 0)), MoveOf(back[0]));
        EXPECT_TRUE(f.device->errors.empty());
    }

    TEST(Renderer3DSkinnedTest, ACrowdOfOneMeshIsOneDrawPerPassEachInstanceInItsOwnPose) {
        SkinnedFixture f;
        f.scene.light.shadow = DirectionalShadow{};
        for (size_t pose = 0; pose < f.poses.size(); ++pose) {
            f.Add(f.body, pose);
        }
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameStorage), 1u);
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DSkinned);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DSkinnedShadowed);
        for (const RecordedDraw& draw : f.device->draws) {
            ASSERT_EQ(draw.instanceCount, f.poses.size());
            for (uint32_t instance = 0; instance < draw.instanceCount; ++instance) {
                for (size_t joint = 0; joint < kPoseJoints; ++joint) {
                    EXPECT_EQ(MoveOf(JointOf(draw, instance, joint)), MoveOf(f.poses[instance][joint])) << instance << ", " << joint;
                }
            }
        }
    }

    TEST(Renderer3DSkinnedTest, MeshesThatFollowEachOtherWithOnePoseSendItOnceAndAStaticMeshSendsNone) {
        SkinnedFixture f;
        // Two characters of two meshes each, a cube between them
        f.Add(f.body, 0);
        f.Add(f.head, 0);
        f.Add(f.cube, 2);
        f.Add(f.body, 1);
        f.Add(f.head, 1);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        ASSERT_EQ(f.device->draws.size(), 3u);
        const RecordedDraw& bodies = f.device->draws[0];
        const RecordedDraw& heads = f.device->draws[1];
        const RecordedDraw& cube = f.device->draws[2];
        EXPECT_EQ(bodies.pipeline->GetDesc().shader, ShaderIds::lit3DSkinned);
        EXPECT_EQ(bodies.storageBytes.size(), 2 * kPoseJoints * sizeof(Mat4));
        for (uint32_t character = 0; character < 2; ++character) {
            EXPECT_EQ(bodies.InstanceAs<InstanceData>(character).params.x, heads.InstanceAs<InstanceData>(character).params.x);
            EXPECT_EQ(MoveOf(JointOf(heads, character, 1)), MoveOf(f.poses[character][1]));
        }
        EXPECT_EQ(cube.pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(cube.InstanceAs<InstanceData>(0).params, Vec4{});

        // Without a skinned mesh nothing is added, whatever joints the instances name
        f.scene.instances = {f.scene.instances[2]};
        const size_t blocks = f.device->CountCommands(GpuCommandKind::AddFrameStorage);
        ASSERT_TRUE(f.Render().has_value());
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameStorage), blocks);
    }

    TEST(Renderer3DSkinnedTest, ADoubleSidedSkinnedMeshIsCulledInNeitherPass) {
        SkinnedFixture f;
        f.scene.light.shadow = DirectionalShadow{};
        f.Add(f.body, 0, Material{.doubleSided = true});
        f.Add(f.head, 0);
        ASSERT_TRUE(f.Render().has_value());

        ASSERT_EQ(f.device->draws.size(), 4u);
        const Array<CullMode, 4> culled{CullMode::None, CullMode::Back, CullMode::None, CullMode::Back};
        for (size_t i = 0; i < culled.size(); ++i) {
            EXPECT_EQ(f.device->draws[i].pipeline->GetDesc().cullMode, culled[i]) << i;
        }
        EXPECT_TRUE(f.device->errors.empty());
    }

    TEST(Renderer3DSkinnedTest, FewerMatricesThanTheMeshNamesAreAnErrorAndNothingIsRecorded) {
        SkinnedFixture f;
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
        f.Add(f.body, 0);
        f.scene.instances.back().joints = {f.poses[0].data(), kPoseJoints - 1};

        EXPECT_FALSE(f.Render().has_value());

        EXPECT_TRUE(f.device->commands.empty());
        EXPECT_EQ(f.device->pipelinesCreated, 0u);
    }

    TEST(Renderer3DSkinnedTest, ADeviceWithoutMemoryForThePosesDrawsTheRest) {
        class NoStorageMemory : public RecordingGpuDevice {
        public:
            GpuFrameStorage AddFrameStorage(Span<const std::byte>, uint32_t) override {
                return {};
            }
        };
        SkinnedFixture f;
        const IntrusivePtr<NoStorageMemory> device = New<NoStorageMemory>();
        const IntrusivePtr<Mesh> body = MakeSkinnedTriangle(*device);
        const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
        f.renderer.SetGpuDevice(device);
        f.scene.light.shadow = DirectionalShadow{};
        f.Add(body, 0);
        f.Add(cube, 0);

        EXPECT_TRUE(f.Render().has_value());

        EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        ASSERT_EQ(device->draws.size(), 2u);
        EXPECT_EQ(device->draws[0].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DInstanced);
        EXPECT_EQ(device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DShadowedInstanced);
    }

    TEST(Renderer3DSkinnedTest, MovingPosesKeepTheOrderAndAllocateNothing) {
        SkinnedFixture f;
        for (int i = 0; i < 16; ++i) {
            f.Add(i % 2 == 0 ? f.body : f.head, static_cast<size_t>(i % 3));
        }
        InstanceBatches batches;
        const auto build = [&] { return batches.Build({f.scene.instances.data(), f.scene.instances.size()}); };
        build();
        const Vec3 moved{7.0f, 8.0f, 9.0f};
        f.poses[0][0] = Mat4::Translation(moved);

        ExpectNoAllocations([&] { EXPECT_FALSE(build()); });

        EXPECT_EQ(MoveOf(At(batches.Joints(), 0)), moved);
    }

    TEST(Renderer3DSkinnedTest, AMixedListIsCulledAsTheBoxOfEachInstanceSays) {
        SkinnedFixture f;
        const IntrusivePtr<Mesh> other = Mesh::Create(*f.device, MakeUnitCube());
        const IntrusivePtr<Mesh> boxless = New<Mesh>(IntrusivePtr<IGpuBuffer>(&f.cube->GetVertexBuffer()), IntrusivePtr<IGpuBuffer>(&f.cube->GetIndexBuffer()), f.cube->IndexCount());
        // Runs of two, so that the box of a static mesh is met again and again, between a skinned instance, one with a box of its own, one
        // with no box at all and another mesh
        const Vector<Mat4> aside(kPoseJoints, Mat4::Translation(Vec3{100.0f, 0.0f, 0.0f}));
        constexpr size_t kKinds = 6;
        constexpr size_t kCount = 36;
        Vector<float> expectedDrawn;
        uint32_t expectedCulled = 0;
        const Frustum camera = Frustum::FromViewProjection(f.scene.camera.ProjectionMatrix(1.0f) * f.scene.camera.ViewMatrix());
        for (size_t i = 0; i < kCount; ++i) {
            const float x = -9.0f + 0.5f * static_cast<float>(i);
            switch ((i / 2) % kKinds) {
                case 0:
                    f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
                    break;
                case 1:
                    f.scene.instances.push_back(MeshInstance{other.Get(), Material{}, Mat4::Identity()});
                    break;
                case 2:
                    // The same mesh, and a pose that sends every other instance out of view
                    f.Add(f.body, 0);
                    f.scene.instances.back().joints = i % 2 == 0 ? Span<const Mat4>{f.poses[0].data(), f.poses[0].size()} : Span<const Mat4>{aside.data(), aside.size()};
                    break;
                case 3:
                    f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
                    f.scene.instances.back().bounds = Aabb{{-0.2f, -0.2f, -0.2f}, {1.5f, 0.2f, 0.2f}};
                    break;
                case 4:
                    f.scene.instances.push_back(MeshInstance{boxless.Get(), Material{}, Mat4::Identity()});
                    break;
                default:
                    f.scene.instances.push_back(MeshInstance{other.Get(), Material{}, Mat4::Identity()});
                    break;
            }
            MeshInstance& instance = f.scene.instances.back();
            instance.model = Mat4::Translation(Vec3{x, 0.0f, 0.0f}) * Mat4::Scale(Vec3{1.0f + 0.1f * static_cast<float>(i % 4), 1.0f, 1.0f});
            const Optional<Aabb> box = WorldBounds(instance);
            if (!box || camera.Intersects(*box)) {
                expectedDrawn.push_back(x);
            } else {
                ++expectedCulled;
            }
        }
        ASSERT_GT(expectedCulled, 0u);
        ASSERT_GT(expectedDrawn.size(), 0u);
        ASSERT_TRUE(f.Render().has_value());

        Vector<float> drawn;
        for (const RecordedDraw& draw : f.device->draws) {
            for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                drawn.push_back((draw.InstanceAs<InstanceData>(i).model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x);
            }
        }
        std::sort(drawn.begin(), drawn.end());
        std::sort(expectedDrawn.begin(), expectedDrawn.end());
        EXPECT_EQ(drawn, expectedDrawn);
        EXPECT_EQ(f.renderer.TakeRenderCounters().culledInstances, expectedCulled);
    }

}  // namespace BECore::Tests
