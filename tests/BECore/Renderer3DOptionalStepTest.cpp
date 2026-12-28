#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/MotionPass.h>
#include <BECore/Renderer/Render3D/OptionalStep.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// One cube under a tonemap
        struct StepFixture {
            StepFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = 320.0f;
                renderer.height = 200.0f;
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
                scene.post.tonemap = Tonemap::Aces;
            }

            /// Records the picture of the next moment alone
            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                scene.temporal.frame = ++moment;
                const std::expected<void, String> drawn = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            [[nodiscard]] bool Draws(PoolString shader) const {
                return eastl::any_of(device->draws.begin(), device->draws.end(), [shader](const RecordedDraw& draw) { return draw.pipeline->GetDesc().shader == shader; });
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
            uint64_t moment = 0;
        };

    }  // namespace

    TEST(OptionalStepTest, ARunOfRefusalsWarnsOnceAndASuccessOrSwitchingOffEndsTheRun) {
        OptionalStep step;
        LogRecorder log;
        uint32_t released = 0;
        bool refused = true;
        const auto run = [&](bool wanted) {
            return step.Prepare(
                wanted, [&]() -> std::expected<void, String> { return refused ? std::unexpected(String("no")) : std::expected<void, String>{}; }, [&] { ++released; }, "OptionalStepTest");
        };
        const auto warnings = [&log] {
            LogEvent::Flush();
            return log.Count(LogLevel::Warning, {"OptionalStepTest: no"});
        };

        EXPECT_FALSE(run(true));
        step.Deactivate();  // lets go of targets, says nothing about the run
        EXPECT_FALSE(run(true));
        EXPECT_EQ(warnings(), 1u);
        EXPECT_EQ(released, 2u);

        refused = false;
        EXPECT_TRUE(run(true));
        EXPECT_TRUE(step.IsActive());
        EXPECT_EQ(released, 2u);
        refused = true;
        EXPECT_FALSE(run(true));
        EXPECT_FALSE(step.IsActive());
        EXPECT_EQ(warnings(), 2u);

        EXPECT_FALSE(run(false));
        EXPECT_EQ(released, 4u);
        EXPECT_FALSE(run(true));
        EXPECT_EQ(warnings(), 3u);

        step.Reset();
        EXPECT_FALSE(run(true));
        EXPECT_EQ(warnings(), 4u);
    }

    TEST(Renderer3DOptionalStepTest, AStepSwitchedOffAndOnAgainMakesNoPipeline) {
        StepFixture f;
        const auto switchSteps = [&f](bool on) {
            f.scene.post.depthOfField.aperture = on ? 0.5f : 0.0f;
            f.scene.post.motionBlur.strength = on ? 1.0f : 0.0f;
            f.scene.post.taa.enabled = on;
            f.scene.ambientOcclusion.strength = on ? 0.75f : 0.0f;
        };
        const Array<PoolString, 4> passes{ShaderIds::depthOfFieldComposite, ShaderIds::motionBlurGather, ShaderIds::temporalResolve, ShaderIds::ambientOcclusion};
        switchSteps(true);
        f.Render();
        const uint32_t pipelines = f.device->pipelinesCreated;

        switchSteps(false);
        f.Render();
        for (const PoolString shader : passes) {
            EXPECT_FALSE(f.Draws(shader)) << shader.ToStringView().data();
        }

        switchSteps(true);
        f.Render();
        for (const PoolString shader : passes) {
            EXPECT_TRUE(f.Draws(shader)) << shader.ToStringView().data();
        }
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
    }

    TEST(Renderer3DOptionalStepTest, ResetForgetsWhatWasWarned) {
        struct Case {
            const char* warning;
            ShaderId refused;
            void (*turnOn)(StepFixture&);
        };
        const auto addSky = [](StepFixture& f) {
            const Array<uint8_t, 4> pixel{};
            Environment3D environment;
            environment.specular = f.renderer.CreateTexture(pixel.data(), 1, 1);
            environment.showSky = true;
            f.scene.environment = environment;
        };
        const Array<Case, 7> cases{
            Case{"motion vectors", MotionPass::MakeCameraPipelineDesc().shader, [](StepFixture& f) { f.scene.post.taa.enabled = true; }},
            Case{"render scale", ShaderIds::upscale, [](StepFixture& f) { f.scene.renderScale = 0.5f; }},
            Case{"tonemap", ShaderIds::tonemapAces, [](StepFixture&) {}},
            Case{"sky is not drawn", ShaderIds::sky, addSky},
            // An environment without its texture is what the lit pass cannot read: nothing is refused
            Case{"environment", ShaderIds::sky, [](StepFixture& f) { f.scene.environment = Environment3D{}; }},
            Case{"ambient occlusion", ShaderIds::ambientOcclusion, [](StepFixture& f) { f.scene.ambientOcclusion.strength = 0.75f; }},
            Case{"depth of field", ShaderIds::depthOfFieldFill, [](StepFixture& f) { f.scene.post.depthOfField.aperture = 0.5f; }},
        };
        for (const Case& test : cases) {
            SCOPED_TRACE(test.warning);
            StepFixture f;
            f.device->refusePipeline = [refused = PoolString(test.refused)](const PipelineDesc& desc) { return desc.shader == refused; };
            test.turnOn(f);
            LogRecorder log;
            const auto warnings = [&log, &test] {
                LogEvent::Flush();
                return log.Count(LogLevel::Warning, {test.warning});
            };

            f.Render();
            f.Render();
            EXPECT_EQ(warnings(), 1u);

            f.renderer3D.Reset();
            f.Render();
            EXPECT_EQ(warnings(), 2u);
        }
    }

    TEST(Renderer3DOptionalStepTest, AFailedAmbientOcclusionKeepsNoTargetOrDepthTexture) {
        StepFixture f;
        f.scene.post.tonemap = Tonemap::None;
        f.scene.ambientOcclusion.strength = 0.75f;
        f.Render();
        Vector<IntrusivePtr<IRenderTarget>> targets;
        IntrusivePtr<IGpuDepthTexture> occluderDepth;
        for (const GpuCommand* command : f.device->CommandsOf(GpuCommandKind::BeginPass)) {
            if (command->pass.target != nullptr) {
                targets.push_back(IntrusivePtr<IRenderTarget>(command->pass.target));
            }
            if (!command->pass.colorAttachment) {
                occluderDepth = IntrusivePtr<IGpuDepthTexture>(Require(command->pass.depth).texture);
            }
        }
        ASSERT_EQ(targets.size(), 2u);
        ASSERT_TRUE(occluderDepth);

        // A surface seen from both sides needs a depth pipeline of its own, which the device refuses
        Material doubleSided;
        doubleSided.doubleSided = true;
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), doubleSided, Mat4::Identity()});
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == PoolString(ShaderIds::shadowDepth3DInstanced); };
        f.Render();
        f.device->commands.clear();
        f.device->draws.clear();

        EXPECT_GT(f.device->pipelinesRefused, 0u);
        for (const IntrusivePtr<IRenderTarget>& target : targets) {
            EXPECT_EQ(target->GetRefCount(), 1);
        }
        EXPECT_EQ(occluderDepth->GetRefCount(), 1);
    }

}  // namespace BECore::Tests
