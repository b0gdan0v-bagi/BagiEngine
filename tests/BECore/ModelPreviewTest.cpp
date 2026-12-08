#include <BECore/AssetViewTargets.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelAnimator.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/AssetInspector/ModelPreview.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_previewed_models";
        constexpr const char* kSample = "test_previewed_models/sample_rig.glb";
        /// A path no file has: a case puts a model of its own into the resource cache under it
        constexpr const char* kMade = "test_previewed_models/made.glb";
        constexpr float kStep = 1.0f / 60.0f;

        class DeviceWithoutBuffers : public RecordingGpuDevice {
        public:
            IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc&, Span<const std::byte>) override {
                ++buffersAsked;
                return {};
            }
            int buffersAsked = 0;
        };

        class DeviceWithoutPipelines : public RecordingGpuDevice {
        public:
            std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc&) override {
                ++pipelinesAsked;
                return std::unexpected(String("this device makes no pipeline"));
            }
            int pipelinesAsked = 0;
        };

        /// A cube of side @p side around @p center, with no skin and no clip
        ModelData CubeModel(const Vec3& center, float side) {
            ModelPrimitive primitive;
            primitive.mesh = MakeUnitCube();
            for (Vertex3D& vertex : primitive.mesh.vertices) {
                vertex.position = vertex.position * side + center;
            }
            ModelData data;
            data.meshes.emplace_back().primitives.push_back(std::move(primitive));
            data.nodes.emplace_back().mesh = 0u;
            return data;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    /// The folder of the sample model is mounted; the current renderer has a GPU device, render targets and a PNG decoder
    class ModelPreviewTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMount), AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData")));
            _device = New<RecordingGpuDevice>();
            _renderer = MakeRenderer(_device);
        }

        void TearDown() override {
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMount));
        }

        /// The new renderer is the current one
        IntrusivePtr<TargetRenderer> MakeRenderer(IntrusivePtr<IGpuDevice> device) {
            IntrusivePtr<TargetRenderer> renderer = New<TargetRenderer>(_targets);
            renderer->SetGpuDevice(std::move(device));
            renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(renderer);
            return renderer;
        }

        /// What a load of kMade answers from now on
        static void Put(ModelData data) {
            const PoolString path = PoolString::Intern(kMade);
            CoreManager::GetResourceManager().Evict(path.ToStringView());
            // The manager has no way to hand it a resource, and the object behind the const view is not const
            const_cast<ResourceCache&>(CoreManager::GetResourceManager().GetCache()).Put(path, ModelResource::Create(path, std::move(data)));
        }

        static ModelData SampleData() {
            return Require(CoreManager::GetResourceManager().Load<ModelResource>(kSample).GetPtr()).GetData();
        }

        static uint32_t ClipNamed(const ModelData& data, StringView name) {
            return Require(FindClip(data, PoolString::Intern(name)));
        }

        /// Where the node `tip` of the sample takes the point one unit above it at rest
        static Vec3 TipOf(ModelPreview& preview) {
            const uint32_t tip = Require(FindNode(Require(preview.GetData()), "tip"_intern));
            return preview.GetNodeMatrices()[tip].TransformPoint({0.0f, 1.0f, 0.0f});
        }

        /// Every node of @p preview stands where @p pose of its model has it
        static void ExpectPose(ModelPreview& preview, const ModelPose& pose) {
            Vector<Mat4> world;
            ComputeWorldMatrices(Require(preview.GetData()), pose, world);
            ASSERT_EQ(preview.GetNodeMatrices().size(), world.size());
            for (size_t i = 0; i < world.size(); ++i) {
                ExpectVecNear(preview.GetNodeMatrices()[i].TransformPoint({1.0f, 1.0f, 1.0f}), world[i].TransformPoint({1.0f, 1.0f, 1.0f}));
            }
        }

        TargetTally _targets;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<TargetRenderer> _renderer;
    };

    TEST_F(ModelPreviewTest, AModelOpensPlayingItsFirstClipInALoop) {
        ModelPreview preview(PoolString::Intern(kSample));
        const ModelData& data = Require(preview.GetData());
        ASSERT_EQ(preview.GetClip(), Optional<uint32_t>(0u));
        ASSERT_EQ(data.clips[0].name, "bend"_intern);
        EXPECT_TRUE(preview.IsPlaying());

        // Half way through a turn of 90 degrees about Z
        preview.Advance(0.5f);
        const float diagonal = std::sqrt(0.5f);
        ExpectVecNear(TipOf(preview), {-diagonal, 1.0f + diagonal, 0.0f});

        preview.Advance(data.clips[0].duration);
        EXPECT_NEAR(preview.GetTime(), 0.5f, 1.0e-4f);
    }

    TEST_F(ModelPreviewTest, ASeekPausesAndTheEndOfAClipIsItsLastPose) {
        ModelPreview preview(PoolString::Intern(kSample));
        const ModelData& data = Require(preview.GetData());

        preview.Seek(data.clips[0].duration);
        EXPECT_FALSE(preview.IsPlaying());
        EXPECT_EQ(preview.GetTime(), data.clips[0].duration);
        ExpectVecNear(TipOf(preview), {-1.0f, 1.0f, 0.0f});

        preview.Advance(0.25f);
        EXPECT_EQ(preview.GetTime(), data.clips[0].duration);

        preview.SetPlaying(true);
        preview.Advance(0.25f);
        EXPECT_NEAR(preview.GetTime(), 0.25f, 1.0e-4f);

        // A clip with stepped keys: just before the end is another pose than the end
        const uint32_t sway = ClipNamed(data, "sway");
        preview.SetPlaying(false);
        preview.SelectClip(sway);
        EXPECT_FALSE(preview.IsPlaying());
        EXPECT_EQ(preview.GetTime(), 0.0f);
        preview.Seek(data.clips[sway].duration * 2.0f);
        ModelPose last;
        ResetToRest(data, last);
        SampleClip(data.clips[sway], data.clips[sway].duration, last);
        ExpectPose(preview, last);
    }

    TEST_F(ModelPreviewTest, TheRestPoseCanBeShownAndStaysStill) {
        ModelPreview preview(PoolString::Intern(kSample));
        preview.SelectClip(std::nullopt);  // before anything was read
        preview.Advance(0.5f);

        EXPECT_FALSE(preview.GetClip().has_value());
        ModelPose rest;
        ResetToRest(Require(preview.GetData()), rest);
        ExpectPose(preview, rest);
    }

    TEST_F(ModelPreviewTest, AReloadKeepsTheClipOfTheSameName) {
        ModelData data = SampleData();
        const uint32_t sway = ClipNamed(data, "sway");
        Put(data);
        ModelPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.GetData(), nullptr);
        preview.SelectClip(sway);

        eastl::swap(data.clips[0], data.clips[sway]);
        Put(data);
        preview.Reload();
        ASSERT_NE(preview.GetData(), nullptr);
        EXPECT_EQ(preview.GetClip(), Optional<uint32_t>(0u));

        preview.SelectClip(std::nullopt);
        preview.Reload();
        ASSERT_NE(preview.GetData(), nullptr);
        EXPECT_FALSE(preview.GetClip().has_value());
    }

    TEST_F(ModelPreviewTest, AClipWithoutALengthAndAModelWithoutClipsAreHarmless) {
        ModelData data = SampleData();
        data.clips.resize(1);
        data.clips[0].duration = 0.0f;
        Put(data);
        ModelPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.GetData(), nullptr);
        preview.Advance(1.0f);
        preview.Seek(3.0f);
        preview.SetPlaying(true);
        preview.Advance(1.0f);
        EXPECT_EQ(preview.GetTime(), 0.0f);
        EXPECT_NE(preview.Render(*_renderer), nullptr);

        data.clips.clear();
        Put(data);
        preview.Reload();
        ASSERT_NE(preview.GetData(), nullptr);
        preview.SelectClip(0u);
        preview.Seek(1.0f);
        preview.Advance(1.0f);
        EXPECT_FALSE(preview.GetClip().has_value());
        EXPECT_NE(preview.Render(*_renderer), nullptr);
    }

    TEST_F(ModelPreviewTest, ThePoseIsDrawnInOneClearedPassIntoTheTarget) {
        ModelPreview preview(PoolString::Intern(kSample));

        const IRenderTarget* const target = preview.Render(*_renderer);
        ASSERT_NE(target, nullptr) << String(preview.GetProblem()).c_str();
        EXPECT_EQ(target->GetWidth(), ModelPreview::kSide);
        EXPECT_EQ(target->GetHeight(), ModelPreview::kSide);
        ASSERT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
        const Vector<const GpuCommand*> passes = _device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 1u);
        EXPECT_EQ(passes[0]->pass.target, target);
        EXPECT_EQ(passes[0]->pass.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(passes[0]->pass.clearColor.a, 255);

        // The bar, skinned, and the plate under it
        ASSERT_EQ(_device->draws.size(), 2u);
        const auto joints = [this] {
            for (const RecordedDraw& draw : _device->draws) {
                if (!draw.storageBytes.empty()) {
                    return draw.storageBytes;
                }
            }
            return Vector<std::byte>();
        };
        const Vector<std::byte> before = joints();
        ASSERT_FALSE(before.empty());

        _device->NewFrame();
        _device->draws.clear();
        preview.Advance(0.5f);
        EXPECT_EQ(preview.Render(*_renderer), target);
        EXPECT_NE(joints(), before);
    }

    TEST_F(ModelPreviewTest, TheCameraHoldsTheWholeModelFromEverySideWhateverItsSize) {
        const struct {
            float yaw;
            float pitch;
        } turns[] = {{0.0f, 0.0f}, {0.8f, 0.6f}, {2.5f, -0.4f}, {0.0f, 10.0f}, {-1.0f, -10.0f}};
        for (const auto& turn : turns) {
            Optional<float> extent;
            for (const float side : {0.01f, 200.0f}) {
                SCOPED_TRACE(testing::Message() << "yaw " << turn.yaw << " pitch " << turn.pitch << " side " << side);
                const Vec3 center{3.0f * side, side, -side};
                Put(CubeModel(center, side));
                ModelPreview preview(PoolString::Intern(kMade));
                ASSERT_NE(preview.GetData(), nullptr);
                preview.Turn(turn.yaw, turn.pitch);

                const Scene3D& scene = preview.FillScene();
                const Mat4 viewProjection = Renderer3D::ViewProjection(scene.camera, 1.0f);
                float farthest = 0.0f;
                for (int corner = 0; corner < 8; ++corner) {
                    const Vec3 offset{(corner & 1) != 0 ? 0.5f : -0.5f, (corner & 2) != 0 ? 0.5f : -0.5f, (corner & 4) != 0 ? 0.5f : -0.5f};
                    const Vec3 point = center + offset * side;
                    const Vec4 clip = viewProjection * Vec4{point.x, point.y, point.z, 1.0f};
                    ASSERT_GT(clip.w, 0.0f);
                    EXPECT_LE(std::abs(clip.x), clip.w);
                    EXPECT_LE(std::abs(clip.y), clip.w);
                    EXPECT_GE(clip.z, 0.0f);
                    EXPECT_LE(clip.z, clip.w);
                    farthest = std::max({farthest, std::abs(clip.x / clip.w), std::abs(clip.y / clip.w)});
                }
                EXPECT_GT(farthest, 0.4f) << "the model fills the view";
                if (extent) {
                    EXPECT_NEAR(farthest, *extent, 1.0e-3f);
                }
                extent = farthest;
                // The light goes with the viewer, so what faces them is lit
                const Vec3 forward = (scene.camera.target - scene.camera.position).Normalized();
                EXPECT_GT(Dot(scene.light.direction.Normalized(), forward), 0.5f);
                EXPECT_FALSE(scene.light.shadow.has_value());
                if (turn.yaw == 0.0f && turn.pitch == 0.0f) {
                    ExpectVecNear(forward, {0.0f, 0.0f, -1.0f});
                }
            }
        }
    }

    TEST_F(ModelPreviewTest, WhatCannotBeDrawnIsASentence) {
        ModelPreview missing("test_previewed_models/missing.glb"_intern);
        EXPECT_EQ(missing.GetData(), nullptr);
        EXPECT_EQ(missing.Render(*_renderer), nullptr);
        EXPECT_TRUE(Contains(missing.GetProblem(), "could not be loaded")) << String(missing.GetProblem()).c_str();

        const IntrusivePtr<TargetRenderer> flat = MakeRenderer({});
        ModelPreview withoutDevice(PoolString::Intern(kSample));
        EXPECT_EQ(withoutDevice.Render(*flat), nullptr);
        EXPECT_TRUE(Contains(withoutDevice.GetProblem(), "cannot draw in 3D")) << String(withoutDevice.GetProblem()).c_str();
        EXPECT_NE(withoutDevice.GetData(), nullptr);

        Put(ModelData{});
        ModelPreview empty(PoolString::Intern(kMade));
        EXPECT_EQ(empty.Render(*_renderer), nullptr);
        EXPECT_TRUE(Contains(empty.GetProblem(), "no mesh")) << String(empty.GetProblem()).c_str();
        EXPECT_EQ(_device->CountCommands(GpuCommandKind::BeginPass), 0u);
        EXPECT_TRUE(std::isfinite(empty.FillScene().camera.position.z));
    }

    TEST_F(ModelPreviewTest, ARefusalIsAskedForOnceAndNotInEveryFrame) {
        const IntrusivePtr<DeviceWithoutBuffers> withoutBuffers = New<DeviceWithoutBuffers>();
        const IntrusivePtr<TargetRenderer> first = MakeRenderer(withoutBuffers);
        ModelPreview preview(PoolString::Intern(kSample));
        EXPECT_EQ(preview.Render(*first), nullptr);
        EXPECT_FALSE(preview.GetProblem().empty());
        const int asked = withoutBuffers->buffersAsked;
        EXPECT_EQ(preview.Render(*first), nullptr);
        EXPECT_FALSE(preview.GetProblem().empty());
        EXPECT_EQ(withoutBuffers->buffersAsked, asked);

        const IntrusivePtr<DeviceWithoutPipelines> withoutPipelines = New<DeviceWithoutPipelines>();
        const IntrusivePtr<TargetRenderer> second = MakeRenderer(withoutPipelines);
        EXPECT_EQ(preview.Render(*second), nullptr);
        EXPECT_TRUE(Contains(preview.GetProblem(), "no pipeline")) << String(preview.GetProblem()).c_str();
        EXPECT_EQ(preview.Render(*second), nullptr);
        EXPECT_EQ(withoutPipelines->pipelinesAsked, 1);

        const IntrusivePtr<TargetRenderer> third = MakeRenderer(_device);
        third->refuses = true;
        _targets.asked = 0;
        EXPECT_EQ(preview.Render(*third), nullptr);
        EXPECT_EQ(preview.Render(*third), nullptr);
        preview.Reload();
        EXPECT_EQ(preview.Render(*third), nullptr);
        EXPECT_TRUE(Contains(preview.GetProblem(), "target")) << String(preview.GetProblem()).c_str();
        EXPECT_EQ(_targets.asked, 1);
    }

    TEST_F(ModelPreviewTest, TheModelLeavesTheRendererOnlyAfterItsGpuIsIdle) {
        auto preview = MakeUnique<ModelPreview>(PoolString::Intern(kSample));
        ASSERT_NE(preview->Render(*_renderer), nullptr);
        const uint32_t buffers = _device->buffersCreated;

        uint32_t waits = _renderer->waitIdleCalls;
        preview->Reload();
        EXPECT_EQ(_renderer->waitIdleCalls, waits + 1);
        ASSERT_NE(preview->Render(*_renderer), nullptr);
        EXPECT_EQ(_device->buffersCreated, 2 * buffers) << "made again";

        const IntrusivePtr<RecordingGpuDevice> device = New<RecordingGpuDevice>();
        const IntrusivePtr<TargetRenderer> other = New<TargetRenderer>(_targets);
        other->SetGpuDevice(device);
        other->SetImageDecoder(&DecodePngOrJpegImage);
        waits = _renderer->waitIdleCalls;
        ASSERT_NE(preview->Render(*other), nullptr);
        EXPECT_EQ(_renderer->waitIdleCalls, waits + 1) << "the first renderer is still the current one";
        EXPECT_EQ(device->buffersCreated, buffers);
        EXPECT_EQ(_targets.alive, 1);

        CoreManager::GetRendererManager().SetRenderer(other);
        waits = other->waitIdleCalls;
        preview.reset();
        EXPECT_EQ(other->waitIdleCalls, waits + 1);
        EXPECT_EQ(_targets.alive, 0);
    }

    TEST_F(ModelPreviewTest, ASteadyFrameOfPlaybackAllocatesNothing) {
        ModelPreview preview(PoolString::Intern(kSample));
        ASSERT_NE(preview.Render(*_renderer), nullptr);
        preview.Advance(kStep);
        EXPECT_FALSE(preview.FillScene().instances.empty());

        ExpectNoAllocations([&preview] {
            for (int i = 0; i < 120; ++i) {  // past a wrap of the clip
                preview.Advance(kStep);
                preview.Turn(kStep, 0.0f);
                preview.FillScene();
            }
        });
    }

}  // namespace BECore::Tests
