#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/DepthOfField.h>
#include <BECore/Renderer/Render3D/DepthOfFieldChain.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kHeight = 1000;
        constexpr float kTanHalfFov = 0.5f;
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();

        DepthOfFieldSettings Lens(float aperture, float focusDistance = 10.0f, float maxBlur = 0.05f) {
            return DepthOfFieldSettings{aperture, focusDistance, maxBlur};
        }

        float Radius(const DepthOfFieldSettings& settings, float viewDepth) {
            return CircleOfConfusion(viewDepth, MakeDepthOfFieldLens(settings, kHeight, kTanHalfFov));
        }

        /// A renderer of an odd size with a device, and a scene of one cube under a tonemap with the depth of field on
        struct Fixture {
            static constexpr uint32_t kOutputWidth = 321;
            static constexpr uint32_t kOutputHeight = 200;

            Fixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
                scene.post.tonemap = Tonemap::Aces;
                scene.post.depthOfField = Lens(0.5f, 4.0f, 0.03f);
            }

            /// Draws a frame and gives the draws of the depth of field in it
            Vector<const RecordedDraw*> Render() {
                const size_t first = device->draws.size();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
                Vector<const RecordedDraw*> draws;
                for (size_t i = first; i < device->draws.size(); ++i) {
                    const PoolString shader = device->draws[i].pipeline->GetDesc().shader;
                    if (shader == ShaderIds::depthOfFieldPrefilter || shader == ShaderIds::depthOfFieldGather || shader == ShaderIds::depthOfFieldFill || shader == ShaderIds::depthOfFieldComposite) {
                        draws.push_back(&device->draws[i]);
                    }
                }
                return draws;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(DepthOfFieldTest, TheCircleOfConfusionIsZeroAtTheFocusAndItsSignSaysTheSide) {
        const DepthOfFieldSettings settings = Lens(0.2f);

        EXPECT_EQ(Radius(settings, 10.0f), 0.0f);
        EXPECT_LT(Radius(settings, 5.0f), 0.0f);
        EXPECT_GT(Radius(settings, 20.0f), 0.0f);
        // A lens twice as wide blurs twice as far, up to the cap
        EXPECT_FLOAT_EQ(Radius(Lens(0.4f), 20.0f), 2.0f * Radius(settings, 20.0f));
        // Far away it comes to the disk of an endless distance: aperture * height / (4 * focus * tan)
        EXPECT_NEAR(Radius(settings, 1.0e7f), 0.2f * kHeight / (4.0f * 10.0f * kTanHalfFov), 0.01f);
    }

    TEST(DepthOfFieldTest, TheLargestBlurCutsBothSidesAndIsItselfCut) {
        EXPECT_FLOAT_EQ(Radius(Lens(100.0f, 10.0f, 0.01f), 1000.0f), 0.01f * kHeight);
        EXPECT_FLOAT_EQ(Radius(Lens(100.0f, 10.0f, 0.01f), 0.1f), -0.01f * kHeight);
        EXPECT_FLOAT_EQ(Radius(Lens(100.0f, 10.0f, 1.0f), 1000.0f), kMaxDepthOfFieldBlur * kHeight);
    }

    TEST(DepthOfFieldTest, SettingsThatAreNotAboveZeroAreOffAndAnEndlessOneStaysANumber) {
        for (const DepthOfFieldSettings& settings : {Lens(0.0f), Lens(-1.0f), Lens(kNan), Lens(1.0f, 0.0f), Lens(1.0f, kNan), Lens(1.0f, 10.0f, 0.0f), Lens(1.0f, 10.0f, kNan)}) {
            EXPECT_FALSE(IsDepthOfFieldOn(settings));
            EXPECT_EQ(Radius(settings, 100.0f), 0.0f);
        }
        constexpr float endless = std::numeric_limits<float>::infinity();
        for (const DepthOfFieldSettings& settings : {Lens(endless), Lens(1.0f, endless), Lens(endless, endless)}) {
            EXPECT_TRUE(std::isfinite(Radius(settings, 10.0f)));
        }
    }

    TEST(DepthOfFieldTest, FourPassesAtHalfSizeRoundedUpAndTheLastBlendsIntoThePicture) {
        Fixture fixture;

        const Vector<const RecordedDraw*> draws = fixture.Render();

        ASSERT_EQ(draws.size(), 4u);
        EXPECT_EQ(draws[0]->pipeline->GetDesc().shader, ShaderIds::depthOfFieldPrefilter);
        EXPECT_EQ(draws[1]->pipeline->GetDesc().shader, ShaderIds::depthOfFieldGather);
        EXPECT_EQ(draws[2]->pipeline->GetDesc().shader, ShaderIds::depthOfFieldFill);
        EXPECT_EQ(draws[3]->pipeline->GetDesc().shader, ShaderIds::depthOfFieldComposite);
        for (size_t i = 0; i < 3; ++i) {
            EXPECT_EQ(draws[i]->viewport.w, 161.0f);
            EXPECT_EQ(draws[i]->viewport.h, 100.0f);
        }
        EXPECT_EQ(draws[3]->viewport.w, static_cast<float>(Fixture::kOutputWidth));

        // The prefilter reads the picture and its depth, the composite writes over the picture the prefilter read
        const IRenderTarget* const picture = draws[0]->targetTextures[0];
        ASSERT_NE(picture, nullptr);
        EXPECT_NE(draws[0]->depthTextures[1], nullptr);
        EXPECT_EQ(draws[3]->depthTextures[2], draws[0]->depthTextures[1]);
        const auto passes = fixture.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_GE(passes.size(), 5u);
        const GpuCommand& composite = *passes[passes.size() - 2];
        EXPECT_EQ(composite.pass.target, picture);
        EXPECT_EQ(composite.pass.colorLoadOp, PassLoadOp::Load);

        const DepthOfFieldConstants constants = draws[3]->ConstantsAs<DepthOfFieldConstants>(ConstantsSlot::Frame);
        const DepthOfFieldLens lens = MakeDepthOfFieldLens(fixture.scene.post.depthOfField, Fixture::kOutputHeight, std::tan(fixture.scene.camera.fovYRadians * 0.5f));
        EXPECT_EQ(constants.farBlur, lens.farBlur);
        EXPECT_EQ(constants.focusDistance, 4.0f);
        EXPECT_EQ(constants.maxBlur, lens.maxBlur);
        EXPECT_EQ(constants.camera.nearPlane, fixture.scene.camera.nearPlane);
        EXPECT_EQ(constants.camera.texelSize.x, 1.0f / static_cast<float>(Fixture::kOutputWidth));
        EXPECT_EQ(constants.halfTexelSize.x, 1.0f / 161.0f);
    }

    TEST(DepthOfFieldTest, TheTargetsFollowTheSizeOfThePictureAndNothingElseIsMadeAgain) {
        Fixture fixture;
        ASSERT_EQ(fixture.Render().size(), 4u);
        const uint32_t targets = fixture.renderer.colorTargetsMade;
        const uint32_t pipelines = fixture.device->pipelinesCreated;
        ASSERT_EQ(fixture.Render().size(), 4u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets);

        fixture.scene.renderScale = 0.5f;
        const Vector<const RecordedDraw*> scaled = fixture.Render();
        ASSERT_EQ(scaled.size(), 4u);
        EXPECT_EQ(scaled[3]->viewport.w, 161.0f);
        EXPECT_EQ(scaled[0]->viewport.w, 81.0f);

        fixture.scene.renderScale = 1.0f;
        fixture.renderer.width = 64.0f;
        fixture.renderer.height = 48.0f;
        const Vector<const RecordedDraw*> resized = fixture.Render();
        ASSERT_EQ(resized.size(), 4u);
        EXPECT_EQ(resized[0]->viewport.w, 32.0f);
        EXPECT_EQ(fixture.device->pipelinesCreated, pipelines + 1);  // the upscale of the scaled frame
    }

    TEST(DepthOfFieldTest, TurningItOffLetsGoOfTheTargetsAndThePipelines) {
        Fixture fixture;
        ASSERT_EQ(fixture.Render().size(), 4u);
        const uint32_t targets = fixture.renderer.colorTargetsMade;
        const uint32_t pipelines = fixture.device->pipelinesCreated;

        fixture.scene.post.depthOfField.aperture = 0.0f;
        EXPECT_TRUE(fixture.Render().empty());
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets);

        fixture.scene.post.depthOfField.aperture = 0.5f;
        ASSERT_EQ(fixture.Render().size(), 4u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets + 3);
        EXPECT_EQ(fixture.device->pipelinesCreated, pipelines + 4);
    }

    TEST(DepthOfFieldTest, ARefusedPipelineOrTargetOrATooSmallOutputIsOneWarningAndThePictureWithoutIt) {
        {
            Fixture fixture;
            fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::depthOfFieldFill; };
            LogRecorder log;
            EXPECT_TRUE(fixture.Render().empty());
            EXPECT_TRUE(fixture.Render().empty());
            EXPECT_EQ(fixture.device->draws.back().pipeline->GetDesc().shader, ShaderIds::tonemapAces);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "depth of field"}), 1u);
        }
        {
            Fixture fixture;
            fixture.renderer.colorTargetLimit = 2;  // the HDR target and one of the three
            LogRecorder log;
            EXPECT_TRUE(fixture.Render().empty());
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "depth of field"}), 1u);
        }
        {
            Fixture fixture;
            fixture.renderer.width = 3.0f;
            LogRecorder log;
            EXPECT_TRUE(fixture.Render().empty());
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "depth of field"}), 1u);
        }
    }

}  // namespace BECore::Tests
