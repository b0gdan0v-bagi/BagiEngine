#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/MotionBatches.h>
#include <BECore/Renderer/Render3D/MotionHistory.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputSide = 64;
        constexpr size_t kPoseJoints = 2;

        Mat4 At(float x) {
            return Mat4::Translation({x, 0.0f, 0.0f});
        }

        float XOf(const Mat4& matrix) {
            return matrix(0, 3);
        }

        Vector<Mat4> Pose(float x, size_t joints = kPoseJoints) {
            return Vector<Mat4>(joints, At(x));
        }

        IntrusivePtr<Mesh> MakeSkinnedTriangle(IGpuDevice& device) {
            Vector<SkinnedVertex3D> vertices(3);
            for (SkinnedVertex3D& vertex : vertices) {
                vertex.joints = {0, 1, 0, 0};
                vertex.weights = {0.5f, 0.5f, 0.0f, 0.0f};
            }
            const Array<uint32_t, 3> indices{0, 1, 2};
            return Mesh::CreateSkinned(device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
        }

    }  // namespace

    TEST(MotionHistoryTest, ACommitMakesWhatWasRecordedLastThePreviousMomentAndARepeatKeepsIt) {
        MotionHistory history;
        history.Begin(TemporalStep::Drop);
        EXPECT_FALSE(history.Find(1).has_value());
        history.Record(1, At(1.0f), {});

        history.Begin(TemporalStep::Commit);
        EXPECT_EQ(XOf(Require(history.Find(1)).model), 1.0f);
        history.Record(1, At(2.0f), {});

        history.Begin(TemporalStep::Repeat);
        EXPECT_EQ(XOf(Require(history.Find(1)).model), 1.0f);
        history.Record(1, At(3.0f), {});

        history.Begin(TemporalStep::Commit);
        EXPECT_EQ(XOf(Require(history.Find(1)).model), 3.0f);
    }

    TEST(MotionHistoryTest, AnIdThatACommitDoesNotSeeIsGoneAndADropForgetsAll) {
        MotionHistory history;
        history.Begin(TemporalStep::Drop);
        history.Record(1, At(1.0f), {});
        history.Record(2, At(2.0f), {});
        history.Begin(TemporalStep::Commit);
        history.Record(1, At(1.0f), {});

        history.Begin(TemporalStep::Commit);
        EXPECT_FALSE(history.Find(2).has_value());
        EXPECT_TRUE(history.Find(1).has_value());

        history.Record(1, At(1.0f), {});
        history.Begin(TemporalStep::Drop);
        EXPECT_FALSE(history.Find(1).has_value());
    }

    TEST(MotionHistoryTest, AnIdIsFoundWhereverTheListHasItNow) {
        MotionHistory history;
        history.Begin(TemporalStep::Drop);
        history.Record(7, At(7.0f), {});
        history.Record(3, At(3.0f), {});
        history.Record(5, At(5.0f), {});
        history.Begin(TemporalStep::Commit);

        for (const uint64_t id : {uint64_t{3}, uint64_t{7}, uint64_t{5}}) {
            EXPECT_EQ(XOf(Require(history.Find(id)).model), static_cast<float>(id));
            history.Record(id, At(0.0f), {});
        }
        EXPECT_FALSE(history.Find(4).has_value());
    }

    TEST(MotionHistoryTest, APoseIsACopyAndASharedOneIsFoundForEachOfItsInstances) {
        MotionHistory history;
        Vector<Mat4> pose = Pose(1.0f);
        history.Begin(TemporalStep::Drop);
        history.Record(1, At(0.0f), {pose.data(), pose.size()});
        history.Record(2, At(0.0f), {pose.data(), pose.size()});
        pose.assign(kPoseJoints, At(9.0f));
        history.Begin(TemporalStep::Commit);

        for (const uint64_t id : {uint64_t{1}, uint64_t{2}}) {
            const MotionHistory::Previous previous = Require(history.Find(id));
            ASSERT_EQ(previous.joints.size(), kPoseJoints);
            EXPECT_EQ(XOf(previous.joints[0]), 1.0f);
        }
    }

    TEST(MotionHistoryTest, AnOriginShiftMovesWhatIsRemembered) {
        MotionHistory history;
        history.Begin(TemporalStep::Drop);
        history.Record(1, At(100.0f), {});
        history.ShiftOrigin({64.0f, 0.0f, 0.0f});
        history.Begin(TemporalStep::Commit);

        EXPECT_EQ(XOf(Require(history.Find(1)).model), 36.0f);
    }

    namespace {

        /// MotionBatches over a history of its own, a picture at a time
        struct BatchFixture {
            BatchFixture() : device(New<RecordingGpuDevice>()), cube(Mesh::Create(*device, MakeUnitCube())), other(Mesh::Create(*device, MakeUnitCube())), body(MakeSkinnedTriangle(*device)) {}

            static MeshInstance Instance(Mesh& mesh, uint64_t id, float x, bool doubleSided = false) {
                MeshInstance instance{&mesh, Material{.doubleSided = doubleSided}, At(x)};
                instance.motionId = id;
                return instance;
            }

            void Picture(const Vector<MeshInstance>& instances, Span<const uint8_t> visibility = {}) {
                history.Begin(step);
                batches.Build({instances.data(), instances.size()}, visibility, history);
                step = TemporalStep::Commit;
            }

            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<Mesh> other;
            IntrusivePtr<Mesh> body;
            MotionHistory history;
            MotionBatches batches;
            TemporalStep step = TemporalStep::Drop;
        };

    }  // namespace

    TEST(MotionBatchesTest, OnlyWhatHasAnIdAndMovedIsGatheredWithBothPlaces) {
        BatchFixture f;
        Vector<MeshInstance> instances{BatchFixture::Instance(*f.cube, 1, 1.0f), BatchFixture::Instance(*f.cube, 2, 2.0f), BatchFixture::Instance(*f.cube, 0, 3.0f)};
        f.Picture(instances);
        EXPECT_TRUE(f.batches.Draws().empty()) << "nothing has moved before the first picture";

        instances[1].model = At(2.5f);
        instances[2].model = At(3.5f);
        f.Picture(instances);

        ASSERT_EQ(f.batches.Instances().size(), 1u);
        EXPECT_EQ(XOf(f.batches.Instances()[0].model), 2.5f);
        EXPECT_EQ(XOf(f.batches.Instances()[0].previousModel), 2.0f);

        f.Picture(instances);
        EXPECT_TRUE(f.batches.Draws().empty()) << "what stands still keeps the camera's motion";
    }

    TEST(MotionBatchesTest, TheMovedAreDrawnByMeshAndCullModeAndOnlyWhereThePictureHasThem) {
        BatchFixture f;
        Vector<MeshInstance> instances{BatchFixture::Instance(*f.cube, 1, 0.0f), BatchFixture::Instance(*f.other, 2, 0.0f), BatchFixture::Instance(*f.cube, 3, 0.0f, true),
                                       BatchFixture::Instance(*f.cube, 4, 0.0f), BatchFixture::Instance(*f.cube, 5, 0.0f)};
        f.Picture(instances);
        for (MeshInstance& instance : instances) {
            instance.model = At(static_cast<float>(instance.motionId));
        }
        const Array<uint8_t, 5> visibility{kDrawnInPicture, kDrawnInPicture, kDrawnInPicture, kDrawnInPicture, kDrawnInShadowMap};
        f.Picture(instances, {visibility.data(), visibility.size()});

        const Span<const MotionBatch> draws = f.batches.Draws();
        ASSERT_EQ(draws.size(), 3u);
        ASSERT_EQ(f.batches.Instances().size(), 4u);
        EXPECT_EQ(draws[0].mesh, f.cube.Get());
        EXPECT_EQ(draws[0].instanceCount, 2u);
        EXPECT_EQ(XOf(f.batches.Instances()[draws[0].firstInstance].model), 1.0f);
        EXPECT_EQ(XOf(f.batches.Instances()[draws[0].firstInstance + 1].model), 4.0f);
        EXPECT_EQ(draws[1].mesh, f.other.Get());
        EXPECT_EQ(draws[2].cull, CullMode::None);
        EXPECT_EQ(XOf(f.batches.Instances()[draws[2].firstInstance].model), 3.0f);

        // Out of the picture it was still recorded: its next move is from where it was there
        instances[4].model = At(6.0f);
        f.Picture(instances);
        ASSERT_EQ(f.batches.Instances().size(), 1u);
        EXPECT_EQ(XOf(f.batches.Instances()[0].previousModel), 5.0f);
    }

    TEST(MotionBatchesTest, OneMeshCulledBackAndFrontIsTwoDraws) {
        BatchFixture f;
        MaterialAsset asset;
        asset.cull = CullMode::Front;
        const IntrusivePtr<MaterialResource> inside = MaterialResource::Create("inside.material.xml"_intern, asset);
        Vector<MeshInstance> instances{BatchFixture::Instance(*f.cube, 1, 0.0f), BatchFixture::Instance(*f.cube, 2, 0.0f)};
        inside->Apply(instances[1].material);
        f.Picture(instances);
        instances[0].model = At(1.0f);
        instances[1].model = At(2.0f);
        f.Picture(instances);

        ASSERT_EQ(f.batches.Draws().size(), 2u);
        EXPECT_EQ(f.batches.Draws()[0].cull, CullMode::Back);
        EXPECT_EQ(f.batches.Draws()[1].cull, CullMode::Front);
    }

    TEST(MotionBatchesTest, AChangedPoseSendsBothPosesAndOneOfAnotherJointCountIsNoMotion) {
        BatchFixture f;
        Vector<Mat4> pose = Pose(1.0f);
        Vector<MeshInstance> instances{BatchFixture::Instance(*f.body, 1, 0.0f), BatchFixture::Instance(*f.body, 2, 0.0f)};
        for (MeshInstance& instance : instances) {
            instance.joints = {pose.data(), pose.size()};
        }
        f.Picture(instances);
        f.Picture(instances);
        EXPECT_TRUE(f.batches.Draws().empty());

        pose.assign(kPoseJoints, At(2.0f));
        f.Picture(instances);

        ASSERT_EQ(f.batches.Draws().size(), 1u);
        EXPECT_TRUE(f.batches.Draws()[0].skinned);
        ASSERT_EQ(f.batches.Instances().size(), 2u);
        // The two share their span, now and before
        ASSERT_EQ(f.batches.Joints().size(), 2 * kPoseJoints);
        for (const MotionInstanceData& moved : f.batches.Instances()) {
            EXPECT_EQ(XOf(f.batches.Joints()[static_cast<size_t>(moved.poses.x)]), 2.0f);
            EXPECT_EQ(XOf(f.batches.Joints()[static_cast<size_t>(moved.poses.y)]), 1.0f);
        }

        const Vector<Mat4> longer = Pose(3.0f, kPoseJoints + 1);
        instances[0].joints = {longer.data(), longer.size()};
        instances[0].model = At(1.0f);
        f.Picture(instances);
        EXPECT_TRUE(f.batches.Draws().empty());
    }

    TEST(MotionBatchesTest, IdsThatSwapTheirPlacesInTheListStayThemselves) {
        BatchFixture f;
        Vector<MeshInstance> instances{BatchFixture::Instance(*f.cube, 1, 1.0f), BatchFixture::Instance(*f.cube, 2, 2.0f)};
        f.Picture(instances);
        eastl::swap(instances[0], instances[1]);

        f.Picture(instances);

        EXPECT_TRUE(f.batches.Draws().empty());
    }

    namespace {

        /// A recording renderer with a device, and a scene of three cubes with ids under a tonemap and the motion view
        struct MovingFixture {
            MovingFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputSide);
                renderer.height = static_cast<float>(kOutputSide);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube());
                for (uint64_t id = 1; id <= 3; ++id) {
                    MeshInstance instance{cube.Get(), Material{}, At(static_cast<float>(id) - 2.0f)};
                    instance.motionId = id;
                    scene.instances.push_back(instance);
                }
                scene.post.tonemap = Tonemap::Aces;
                scene.post.view = PostView::Motion;
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> drawn = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// The draws of the moved instances of the last picture
            [[nodiscard]] Vector<const RecordedDraw*> ObjectDraws() const {
                Vector<const RecordedDraw*> found;
                for (const RecordedDraw& draw : device->draws) {
                    const PoolString shader = draw.pipeline->GetDesc().shader;
                    if (shader == PoolString(ShaderIds::objectMotion) || shader == PoolString(ShaderIds::objectMotionSkinned)) {
                        found.push_back(&draw);
                    }
                }
                return found;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(ObjectMotionPassTest, OnlyWhatMovedIsDrawnOverTheCamerasMotion) {
        MovingFixture f;
        f.Render();
        f.Render();
        EXPECT_TRUE(f.ObjectDraws().empty()) << "a still scene";

        f.scene.instances[1].model = At(0.25f);
        f.Render();

        const Vector<const RecordedDraw*> moved = f.ObjectDraws();
        ASSERT_EQ(moved.size(), 1u);
        EXPECT_EQ(moved[0]->instanceCount, 1u);
        EXPECT_EQ(XOf(moved[0]->InstanceAs<MotionInstanceData>(0).model), 0.25f);
        EXPECT_EQ(XOf(moved[0]->InstanceAs<MotionInstanceData>(0).previousModel), 0.0f);
        const ObjectMotionConstants constants = moved[0]->ConstantsAs<ObjectMotionConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.viewProjection, Renderer3D::ViewProjection(f.scene.camera, 1.0f));
        EXPECT_EQ(constants.currentViewProjection, constants.viewProjection);
        EXPECT_EQ(constants.previousViewProjection, constants.viewProjection);
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 3u) << "the moved are drawn in the motion pass, after the camera's triangle";
        EXPECT_EQ(moved[0]->depthTextures[0], Require(passes[0]->pass.depth).texture);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::cameraMotion);
        EXPECT_EQ(f.device->draws[2].pipeline, moved[0]->pipeline);
    }

    TEST(ObjectMotionPassTest, AMovedPoseIsDrawnWithBothInOneStorageBlock) {
        MovingFixture f;
        const IntrusivePtr<Mesh> body = MakeSkinnedTriangle(*f.device);
        Vector<Mat4> pose = Pose(0.0f);
        f.scene.instances[0].mesh = body.Get();
        f.scene.instances[0].joints = {pose.data(), pose.size()};
        f.scene.instances[0].material.doubleSided = true;
        f.Render();

        pose.assign(kPoseJoints, At(0.5f));
        f.Render();

        const Vector<const RecordedDraw*> moved = f.ObjectDraws();
        ASSERT_EQ(moved.size(), 1u);
        EXPECT_EQ(moved[0]->pipeline->GetDesc().shader, ShaderIds::objectMotionSkinned);
        EXPECT_EQ(moved[0]->pipeline->GetDesc().cullMode, CullMode::None);
        EXPECT_EQ(moved[0]->storageBytes.size(), 2 * kPoseJoints * sizeof(Mat4));
    }

    TEST(ObjectMotionPassTest, ARefusedPipelineLeavesTheCamerasMotionAndWarnsOnce) {
        MovingFixture f;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == PoolString(ShaderIds::objectMotion); };
        LogRecorder log;
        for (int picture = 0; picture < 4; ++picture) {
            f.scene.instances[0].model = At(static_cast<float>(picture));
            f.Render();
        }

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"motion vectors"}), 1u);
        EXPECT_TRUE(f.ObjectDraws().empty());
        ASSERT_EQ(f.device->draws.size(), 3u);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::cameraMotion);
    }

    namespace {

        /// The draws of @p shader in the last picture of @p device
        Vector<const RecordedDraw*> DrawsOf(const RecordingGpuDevice& device, PoolString shader) {
            Vector<const RecordedDraw*> found;
            for (const RecordedDraw& draw : device.draws) {
                if (draw.pipeline->GetDesc().shader == shader) {
                    found.push_back(&draw);
                }
            }
            return found;
        }

        /// A set of three copies: a group of two that bends and a rigid one of one
        struct BendingSet {
            void AddTo(Scene3D& scene, IGpuDevice& device, Mesh& mesh) {
                Array<InstanceData, 3> data;
                data.fill(InstanceBatches::MakeData(MeshInstance{&mesh, Material{}, Mat4::Identity()}));
                buffer = device.CreateBuffer({BufferUsage::Vertex, sizeof(data), "BendingSet"_intern}, {reinterpret_cast<const std::byte*>(data.data()), sizeof(data)});
                const Aabb around{Vec3{-1.0f, -1.0f, -1.0f}, Vec3{1.0f, 1.0f, 1.0f}};
                groups = {InstanceGroup{.bounds = around, .first = 0, .count = 2, .sway = 0.5f}, InstanceGroup{.bounds = around, .first = 2, .count = 1}};
                scene.instanceSets = {InstanceSet{&mesh, Material{}, buffer.Get(), {groups.data(), groups.size()}}};
                scene.wind = Wind3D{.strength = 1.0f};
            }

            IntrusivePtr<IGpuBuffer> buffer;
            Array<InstanceGroup, 2> groups;
        };

    }  // namespace

    TEST(MotionRedrawPassTest, TheBendingGroupsAreDrawnOnlyWhileTheWindMovesThem) {
        MovingFixture f;
        BendingSet set;
        set.AddTo(f.scene, *f.device, *f.cube);
        const auto bent = [&] { return DrawsOf(*f.device, PoolString(ShaderIds::objectMotionWind)); };
        f.Render();
        f.Render();
        EXPECT_TRUE(bent().empty()) << "a wind that stands still";

        const WindConstants before = MakeWindConstants(f.scene.wind);
        f.scene.wind.time = 0.3;
        f.Render();

        Vector<const RecordedDraw*> draws = bent();
        ASSERT_EQ(draws.size(), 1u) << "the rigid group has the camera's motion";
        EXPECT_EQ(draws[0]->instanceBuffer, set.buffer.Get());
        EXPECT_EQ(draws[0]->firstInstance, 0u);
        EXPECT_EQ(draws[0]->instanceCount, 2u);
        WindMotionConstants constants = draws[0]->ConstantsAs<WindMotionConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.windPhase, MakeWindConstants(f.scene.wind).windPhase);
        EXPECT_EQ(constants.previousWindPhase, before.windPhase);

        // The wind that stops lets the plants spring back, once
        f.scene.wind.strength = 0.0f;
        f.Render();
        draws = bent();
        ASSERT_EQ(draws.size(), 1u);
        constants = draws[0]->ConstantsAs<WindMotionConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.wind.z, 0.0f);
        EXPECT_EQ(constants.previousWind.z, 1.0f);
        f.Render();
        EXPECT_TRUE(bent().empty());
    }

    TEST(MotionRedrawPassTest, SeeThroughInstancesAndBillboardsAreAddedToTheReactiveShare) {
        MovingFixture f;
        const IntrusivePtr<Mesh> body = MakeSkinnedTriangle(*f.device);
        const Vector<Mat4> pose = Pose(0.0f);
        f.scene.instances[0].mesh = body.Get();
        f.scene.instances[0].joints = {pose.data(), pose.size()};
        f.Render();
        EXPECT_TRUE(DrawsOf(*f.device, PoolString(ShaderIds::motionReactive)).empty()) << "nothing see-through";
        EXPECT_TRUE(DrawsOf(*f.device, PoolString(ShaderIds::motionReactiveSkinned)).empty());

        f.scene.instances[0].material.tint.a = 128;
        f.scene.instances[2].material.tint.a = 128;
        const Array<Billboard, 2> alpha{Billboard{.position = {0.0f, 0.0f, 0.0f}}, Billboard{.position = {0.5f, 0.0f, 0.0f}}};
        const Array<Billboard, 1> added{Billboard{.position = {0.0f, 0.5f, 0.0f}}};
        f.scene.billboardGroups = {BillboardGroup{.billboards = {alpha.data(), alpha.size()}}, BillboardGroup{.billboards = {added.data(), added.size()}, .blend = BlendMode::Add}};
        f.Render();

        const Vector<const RecordedDraw*> meshes = DrawsOf(*f.device, PoolString(ShaderIds::motionReactive));
        ASSERT_EQ(meshes.size(), 1u) << "the opaque instance is no part of it";
        EXPECT_EQ(meshes[0]->instanceCount, 1u);
        EXPECT_EQ(XOf(meshes[0]->InstanceAs<InstanceData>(0).model), 1.0f);
        const Vector<const RecordedDraw*> skinned = DrawsOf(*f.device, PoolString(ShaderIds::motionReactiveSkinned));
        ASSERT_EQ(skinned.size(), 1u);
        EXPECT_EQ(skinned[0]->storageBytes.size(), kPoseJoints * sizeof(Mat4));
        const Vector<const RecordedDraw*> particles = DrawsOf(*f.device, PoolString(ShaderIds::motionReactiveBillboard));
        uint32_t quads = 0;
        for (const RecordedDraw* draw : particles) {
            quads += draw->instanceCount;
        }
        EXPECT_EQ(quads, 3u) << "every billboard, whatever its blend";
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 3u) << "all in the motion pass";
        for (const Vector<const RecordedDraw*>& draws : {meshes, skinned, particles}) {
            for (const RecordedDraw* draw : draws) {
                EXPECT_EQ(draw->pipeline->GetDesc().blend, BlendMode::Add);
                EXPECT_EQ(draw->depthTextures[1], Require(passes[0]->pass.depth).texture) << "behind the lit depth nothing counts";
            }
        }
    }

    TEST(ObjectMotionPassTest, ASteadyPictureAllocatesNothing) {
        MovingFixture f;
        float x = 0.0f;
        BendingSet set;
        const Array<Billboard, 2> billboards{Billboard{.position = {0.0f, 0.0f, 0.0f}}, Billboard{.position = {0.5f, 0.0f, 0.0f}}};
        const auto picture = [&] {
            x += 0.125f;
            f.scene.wind.time = x;
            f.scene.instances[1].model = At(x);
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        };
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        f.cube = Mesh::Create(*quiet, MakeUnitCube());
        for (MeshInstance& instance : f.scene.instances) {
            instance.mesh = f.cube.Get();
        }
        set.AddTo(f.scene, *quiet, *f.cube);
        f.scene.instances[0].material.tint.a = 128;
        f.scene.billboardGroups = {BillboardGroup{.billboards = {billboards.data(), billboards.size()}}};
        for (int warm = 0; warm < 3; ++warm) {
            picture();
        }

        ExpectNoAllocations([&] {
            picture();
            // What moves for the first time asks for nothing either
            f.scene.instances[2].model = At(x);
            picture();
        });
    }

}  // namespace BECore::Tests
