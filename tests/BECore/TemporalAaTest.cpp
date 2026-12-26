#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;
        constexpr float kOutputAspect = static_cast<float>(kOutputWidth) / static_cast<float>(kOutputHeight);

        /// A recording renderer with a device, and a scene of one cube under a tonemap with temporal anti-aliasing
        struct TemporalFixture {
            TemporalFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
                scene.post.tonemap = Tonemap::Aces;
                scene.post.taa.enabled = true;
            }

            /// Records one picture alone, so that the commands and draws are those of it
            void Render() {
                device->commands.clear();
                device->draws.clear();
                const std::expected<void, String> drawn = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            void Render(uint64_t key) {
                scene.temporal.frame = key;
                Render();
            }

            [[nodiscard]] Vector<PoolString> Shaders() const {
                Vector<PoolString> shaders;
                for (const RecordedDraw& draw : device->draws) {
                    shaders.push_back(draw.pipeline->GetDesc().shader);
                }
                return shaders;
            }

            /// The draw of @p shader of the last picture, or null
            [[nodiscard]] const RecordedDraw* FindDraw(PoolString shader) const {
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().shader == shader) {
                        return &draw;
                    }
                }
                return nullptr;
            }

            [[nodiscard]] const RecordedDraw& Resolve() const {
                return Require(FindDraw(ShaderIds::temporalResolve));
            }

            [[nodiscard]] TemporalResolveConstants Constants() const {
                return Resolve().ConstantsAs<TemporalResolveConstants>(ConstantsSlot::Frame);
            }

            /// Whether the last picture blended a history in
            [[nodiscard]] bool HasHistory() const {
                return Constants().blend.y > 0.0f;
            }

            /// The target each pass of the last picture drew into, and the depth it cleared and wrote, in order
            [[nodiscard]] Vector<PassDesc> Passes() const {
                Vector<PassDesc> passes;
                for (const GpuCommand* command : device->CommandsOf(GpuCommandKind::BeginPass)) {
                    passes.push_back(command->pass);
                }
                return passes;
            }

            /// Passes()[0] is the lit one without a shadow and Passes()[2] the resolve, which writes the history
            [[nodiscard]] const IRenderTarget* WrittenHistory() const {
                return Passes()[2].target;
            }

            [[nodiscard]] const IGpuDepthTexture* LitDepth() const {
                return Passes()[0].depth->texture;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        Mat4 LitViewProjection(const TemporalFixture& f) {
            return Require(f.FindDraw(ShaderIds::lit3DInstanced)).ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection;
        }

    }  // namespace

    TEST(TemporalAaTest, TheJitterIsOfTheKeyAloneWithinHalfAPixelAndCentred) {
        Vec2 sum;
        for (uint64_t key = 0; key < kJitterLength; ++key) {
            const Vec2 jitter = JitterOfKey(key);
            EXPECT_LT(std::abs(jitter.x), 0.5f);
            EXPECT_LT(std::abs(jitter.y), 0.5f);
            EXPECT_EQ(jitter, JitterOfKey(key + 3 * kJitterLength));
            for (uint64_t other = 0; other < key; ++other) {
                EXPECT_NE(jitter, JitterOfKey(other));
            }
            sum = sum + jitter;
        }
        EXPECT_NEAR(sum.x, 0.0f, 1e-5f);
        EXPECT_NEAR(sum.y, 0.0f, 1e-5f);
    }

    TEST(TemporalAaTest, AJitteredProjectionMovesEveryPointByTheSameShareOfThePicture) {
        Camera3D camera;
        const Mat4 plain = camera.ProjectionMatrix(kOutputAspect) * camera.ViewMatrix();
        const Vec2 jitter{0.01f, -0.02f};
        const Mat4 jittered = JitteredProjection(plain, jitter);

        for (const Vec3& point : {Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.5f, -0.5f, 3.0f}, Vec3{-7.0f, 4.0f, -40.0f}}) {
            const Vec2 moved = UvOfClip(jittered * Vec4(point, 1.0f)) - UvOfClip(plain * Vec4(point, 1.0f));
            EXPECT_NEAR(moved.x, jitter.x, 1e-5f);
            EXPECT_NEAR(moved.y, jitter.y, 1e-5f);
        }
    }

    TEST(TemporalAaPassTest, ItRunsAfterTheMotionPassAndAheadOfEveryOtherStep) {
        TemporalFixture f;
        f.scene.post.depthOfField.aperture = 0.5f;
        f.scene.post.bloom.strength = 1.0f;
        f.scene.post.bloom.levels = 1;

        f.Render(1);

        EXPECT_EQ(f.Shaders(), (Vector<PoolString>{ShaderIds::lit3DInstanced, ShaderIds::cameraMotion, ShaderIds::temporalResolve, ShaderIds::temporalSharpen, ShaderIds::depthOfFieldPrefilter,
                                                   ShaderIds::depthOfFieldGather, ShaderIds::depthOfFieldFill, ShaderIds::depthOfFieldComposite, ShaderIds::bloomThreshold, ShaderIds::bloomUpsample,
                                                   ShaderIds::tonemapAces}));
        const Vector<PassDesc> passes = f.Passes();
        // The sharpened history replaces what the lit pass drew, which the steps after it read
        EXPECT_EQ(f.device->draws[3].targetTextures[0], passes[2].target);
        EXPECT_EQ(passes[3].target, passes[0].target);
        EXPECT_EQ(f.Resolve().targetTextures[0], passes[0].target);
        EXPECT_EQ(f.Resolve().targetTextures[2], passes[1].target);
        EXPECT_EQ(f.Resolve().depthTextures[3], f.LitDepth());
    }

    TEST(TemporalAaPassTest, TheLitPictureIsJitteredByTheKeyAndTheMotionIsNot) {
        TemporalFixture f;
        const Mat4 plain = Renderer3D::ViewProjection(f.scene.camera, kOutputAspect);

        for (const uint64_t key : {uint64_t{2}, uint64_t{5}}) {
            f.Render(key);
            const Vec2 pixels = JitterOfKey(key);
            const Vec2 jitter{pixels.x / static_cast<float>(kOutputWidth), pixels.y / static_cast<float>(kOutputHeight)};

            EXPECT_EQ(LitViewProjection(f), JitteredProjection(plain, jitter)) << key;
            const CameraMotionConstants motion = Require(f.FindDraw(ShaderIds::cameraMotion)).ConstantsAs<CameraMotionConstants>(ConstantsSlot::Frame);
            EXPECT_EQ(motion.previousFromView, PreviousFromView({f.scene.camera, kOutputAspect}, {f.scene.camera, kOutputAspect}));
            EXPECT_EQ(motion.jitter.x, jitter.x);
            EXPECT_EQ(motion.jitter.y, jitter.y);
            EXPECT_EQ(f.Constants().jitter.x, jitter.x);
        }
    }

    TEST(TemporalAaPassTest, ARepeatedKeyReadsAndWritesTheSameAndANewOneSwapsThemWithTheDepth) {
        TemporalFixture f;

        f.Render(1);
        EXPECT_FALSE(f.HasHistory());
        const IRenderTarget* const first = f.WrittenHistory();
        const IGpuDepthTexture* const firstDepth = f.LitDepth();

        f.Render(2);
        const IRenderTarget* const second = f.WrittenHistory();
        const IGpuDepthTexture* const secondDepth = f.LitDepth();
        const Vec4 jitter = f.Constants().jitter;
        EXPECT_TRUE(f.HasHistory());
        EXPECT_NE(second, first);
        EXPECT_NE(secondDepth, firstDepth);
        EXPECT_EQ(f.Resolve().targetTextures[1], first);
        EXPECT_EQ(f.Resolve().depthTextures[4], firstDepth);

        f.Render(2);
        EXPECT_EQ(f.WrittenHistory(), second);
        EXPECT_EQ(f.LitDepth(), secondDepth);
        EXPECT_EQ(f.Resolve().targetTextures[1], first);
        EXPECT_EQ(f.Resolve().depthTextures[4], firstDepth);
        EXPECT_EQ(f.Constants().jitter, jitter);

        f.Render(3);
        EXPECT_EQ(f.WrittenHistory(), first);
        EXPECT_EQ(f.LitDepth(), firstDepth);
        EXPECT_EQ(f.Resolve().targetTextures[1], second);
        EXPECT_EQ(f.Resolve().depthTextures[4], secondDepth);
        // The previous jitter is that of the previous moment, which its depth was drawn with
        EXPECT_EQ(f.Constants().jitter.z, jitter.x);
        EXPECT_EQ(f.Constants().jitter.w, jitter.y);
    }

    TEST(TemporalAaPassTest, TheFirstMomentsCountAlikeUntilTheNewestKeepsItsWeight) {
        TemporalFixture f;
        Vector<float> weights;
        for (uint64_t key = 1; key <= 12; ++key) {
            f.Render(key);
            weights.push_back(f.Constants().blend.x);
        }

        EXPECT_EQ(weights[0], 1.0f);
        EXPECT_EQ(weights[1], 0.5f);
        EXPECT_FLOAT_EQ(weights[2], 1.0f / 3.0f);
        EXPECT_EQ(weights[10], weights[11]);
        EXPECT_GT(weights[11], 0.0f);
    }

    TEST(TemporalAaPassTest, EverythingThatBreaksTheChainOfMomentsDropsTheHistory) {
        TemporalFixture f;
        uint64_t key = 0;
        const auto settle = [&f, &key] {
            f.Render(++key);
            f.Render(++key);
            EXPECT_TRUE(f.HasHistory());
        };
        const auto next = [&f, &key] {
            f.Render(++key);
            return f.HasHistory();
        };

        settle();
        f.scene.temporal.cut = 1;
        EXPECT_FALSE(next());

        settle();
        f.scene.renderScale = 0.5f;
        EXPECT_FALSE(next());

        settle();
        const Vector<MeshInstance> instances = f.scene.instances;
        f.scene.instances.clear();
        f.Render(++key);
        f.scene.instances = instances;
        EXPECT_FALSE(next());

        settle();
        f.scene.post.view = PostView::Motion;
        f.Render(++key);
        EXPECT_EQ(f.FindDraw(ShaderIds::temporalResolve), nullptr);
        f.scene.post.view = PostView::Picture;
        EXPECT_FALSE(next());

        settle();
        f.scene.post.taa.enabled = false;
        f.Render(++key);
        f.scene.post.taa.enabled = true;
        EXPECT_FALSE(next());

        settle();
        f.scene.post.tonemap = Tonemap::None;
        f.Render(++key);
        f.scene.post.tonemap = Tonemap::Aces;
        EXPECT_FALSE(next());

        settle();
        f.renderer3D.Reset();
        EXPECT_FALSE(next());

        settle();
        f.device = New<RecordingGpuDevice>();
        f.renderer.SetGpuDevice(f.device);
        f.cube = Mesh::Create(*f.device, MakeUnitCube(), "cube"_intern);
        f.scene.instances[0].mesh = f.cube.Get();
        EXPECT_FALSE(next());
    }

    TEST(TemporalAaPassTest, OffItRecordsWhatARendererThatNeverHadItRecords) {
        TemporalFixture f;
        TemporalFixture plain;
        plain.scene.post.taa.enabled = false;
        f.Render(1);
        f.Render(2);
        f.scene.post.taa.enabled = false;
        f.Render(3);
        plain.Render(3);

        EXPECT_EQ(f.Shaders(), plain.Shaders());
        EXPECT_EQ(f.device->commands.size(), plain.device->commands.size());
        EXPECT_EQ(LitViewProjection(f), LitViewProjection(plain));
        const uint32_t depthTextures = plain.device->depthTexturesCreated;
        plain.Render(4);
        EXPECT_EQ(plain.device->depthTexturesCreated, depthTextures);
        EXPECT_EQ(depthTextures, 1u);
    }

    TEST(TemporalAaPassTest, ARefusedPipelineIsOneWarningAndAPictureWithoutJitter) {
        TemporalFixture f;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == PoolString(ShaderIds::temporalResolve); };
        LogRecorder log;

        f.Render(1);
        f.Render(2);

        EXPECT_EQ(f.Shaders(), (Vector<PoolString>{ShaderIds::lit3DInstanced, ShaderIds::tonemapAces}));
        EXPECT_EQ(LitViewProjection(f), Renderer3D::ViewProjection(f.scene.camera, kOutputAspect));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"temporal anti-aliasing"}), 1u);
        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames());
    }

    TEST(TemporalAaPassTest, FramesAreNeededUntilAJitterCycleHasPassedSinceTheLastChange) {
        TemporalFixture f;
        f.scene.instances[0].motionId = 1;
        uint64_t key = 0;
        const auto settlesAfter = [&f, &key] {
            uint32_t moments = 0;
            while (f.renderer3D.NeedsTemporalFrames() && moments < 3 * kJitterLength) {
                f.Render(++key);
                ++moments;
            }
            return moments;
        };

        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames());
        f.Render(++key);
        EXPECT_EQ(settlesAfter(), kJitterLength);
        // Drawing the same moment again brings it no nearer
        f.scene.temporal.cut = 1;
        f.Render(++key);
        f.Render(key);
        EXPECT_EQ(settlesAfter(), kJitterLength);

        f.scene.camera.position.x += 1.0f;
        f.Render(++key);
        EXPECT_EQ(settlesAfter(), kJitterLength);

        f.scene.instances[0].model = Mat4::Translation({1.0f, 0.0f, 0.0f});
        f.Render(++key);
        EXPECT_EQ(settlesAfter(), kJitterLength);

        f.scene.post.taa.enabled = false;
        f.Render(++key);
        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames());
    }

    TEST(TemporalAaPassTest, TheSharpnessIsHeldBetweenNoneAndAll) {
        TemporalFixture f;
        const auto sharpness = [&f](float asked) {
            f.scene.post.taa.sharpness = asked;
            f.Render();
            return Require(f.FindDraw(ShaderIds::temporalSharpen)).ConstantsAs<TemporalSharpenConstants>(ConstantsSlot::Frame).params.x;
        };

        EXPECT_EQ(sharpness(-1.0f), 0.0f);
        EXPECT_EQ(sharpness(std::nanf("")), 0.0f);
        EXPECT_EQ(sharpness(0.5f), 0.5f);
        EXPECT_EQ(sharpness(7.0f), 1.0f);
    }

    TEST(TemporalAaPassTest, ASteadyPictureAllocatesNothing) {
        TemporalFixture f;
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        f.cube = Mesh::Create(*quiet, MakeUnitCube());
        f.scene.instances[0].mesh = f.cube.Get();
        uint64_t key = 0;
        const auto picture = [&f, &key] {
            f.scene.temporal.frame = ++key;
            ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, PassDesc{}).has_value());
        };
        for (int warm = 0; warm < 3; ++warm) {
            picture();
        }

        ExpectNoAllocations([&] {
            picture();
            picture();
        });
    }

}  // namespace BECore::Tests
