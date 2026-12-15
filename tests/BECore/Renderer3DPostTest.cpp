#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/PostChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;
        constexpr uint32_t kShadowResolution = 64;
        constexpr float kShadowRadius = 10.0f;

        /// A recording renderer with a device, and a scene of one lit cube
        struct PostFixture {
            PostFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
            }

            std::expected<void, String> Render(PassLoadOp loadOp = PassLoadOp::Load) {
                PassDesc base;
                base.colorLoadOp = loadOp;
                base.clearColor = Color{10, 20, 30, 255};
                return renderer3D.Render(renderer, scene, base);
            }

            /// The kinds of the recorded commands that open, end or draw: the shape of the frame
            Vector<GpuCommandKind> Shape() const {
                Vector<GpuCommandKind> kinds;
                for (const GpuCommand& command : device->commands) {
                    if (command.kind == GpuCommandKind::BeginPass || command.kind == GpuCommandKind::EndPass || command.kind == GpuCommandKind::DrawIndexed) {
                        kinds.push_back(command.kind);
                    }
                }
                return kinds;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        PostSettings Settings(Tonemap tonemap, float exposure = 1.0f) {
            return PostSettings{tonemap, exposure};
        }

        const Vector<GpuCommandKind> kPlainShape{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};

    }  // namespace

    TEST(Renderer3DPostTest, WithoutATonemapThePassIsTheStraightOneAndNoTargetIsMade) {
        PostFixture f;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        const PassDesc& pass = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(pass.target, nullptr);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Output);
    }

    TEST(Renderer3DPostTest, ATonemapDrawsTheLitPassIntoTheFloatTargetAndThenTonemapsOverTheOutput) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces, 2.0f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const Vector<GpuCommandKind> expected{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass,
                                              GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};
        EXPECT_EQ(f.Shape(), expected);
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        const PassDesc& lit = passes[0]->pass;
        const PassDesc& tonemap = passes[1]->pass;
        ASSERT_NE(lit.target, nullptr);
        EXPECT_EQ(lit.target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(lit.target->GetWidth(), kOutputWidth);
        EXPECT_EQ(lit.target->GetHeight(), kOutputHeight);
        ASSERT_TRUE(lit.depth.has_value());
        EXPECT_EQ(lit.depth->texture->GetWidth(), kOutputWidth);
        EXPECT_EQ(tonemap.target, nullptr);
        EXPECT_FALSE(tonemap.depth.has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(f.device->draws[1].targetTextures[0], lit.target);
        EXPECT_EQ(f.device->draws[1].ConstantsAs<TonemapConstants>(ConstantsSlot::Frame).exposure, 2.0f);
    }

    TEST(Renderer3DPostTest, TheFloatTargetStartsWithTheCallersClearColorOrWithWhatTheOutputStartsWith) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Agx);
        ASSERT_TRUE(f.Render(PassLoadOp::Clear).has_value());
        const PassDesc& cleared = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(cleared.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(cleared.clearColor.b, 30);

        f.device->commands.clear();
        ASSERT_TRUE(f.Render(PassLoadOp::Load).has_value());
        const PassDesc& loaded = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(loaded.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(loaded.clearColor.b, f.renderer.GetOutputClearColor().b);
        EXPECT_NE(loaded.clearColor.b, 30);
    }

    TEST(Renderer3DPostTest, AShadowMapComesFirstAndTheTonemapLast) {
        PostFixture f;
        f.scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
        f.scene.light.shadow = DirectionalShadow{.radius = kShadowRadius, .resolution = kShadowResolution};
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 3u);
        EXPECT_FALSE(passes[0]->pass.colorAttachment);
        EXPECT_EQ(passes[1]->pass.target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(passes[2]->pass.target, nullptr);
        ASSERT_EQ(f.device->draws.size(), 3u);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DShadowedInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float);
    }

    TEST(Renderer3DPostTest, ADeviceWithoutTheFloatFormatDrawsTheStraightPassAndSaysWhyOnce) {
        PostFixture f;
        f.device->supportsRgba16Float = false;
        f.scene.post = Settings(Tonemap::Aces);
        LogRecorder log;

        ASSERT_TRUE(f.Render().has_value());
        ASSERT_TRUE(f.Render().has_value());

        const Vector<GpuCommandKind> twice{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass,
                                           GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};
        EXPECT_EQ(f.Shape(), twice);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Output);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "tonemap"}), 1u);
    }

    TEST(Renderer3DPostTest, AnExposureThatIsNotPositiveIsTheStraightPass) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces, 0.0f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
    }

    TEST(Renderer3DPostTest, SwitchingTheTonemapOnAndOffRemakesNothingTheRendererHas) {
        PostFixture f;
        ASSERT_TRUE(f.Render().has_value());
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        const uint32_t made = f.device->pipelinesCreated;
        f.scene.post = Settings(Tonemap::None);
        ASSERT_TRUE(f.Render().has_value());
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(made, 3u);  // the lit pipeline of each format and the tonemap
        EXPECT_EQ(f.device->pipelinesCreated, made);
    }

    TEST(Renderer3DPostTest, ASceneWithoutAMeshRecordsNothingWhateverItsTonemap) {
        PostFixture f;
        f.scene.instances[0].mesh = nullptr;
        f.scene.post = Settings(Tonemap::Aces);

        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->commands.empty());
        EXPECT_EQ(f.device->pipelinesCreated, 0u);
    }

    TEST(Renderer3DPostTest, AResizeOfTheOutputMakesTheTargetAgain) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        f.renderer.width = static_cast<float>(kOutputWidth * 2);
        f.device->commands.clear();
        ASSERT_TRUE(f.Render().has_value());

        const PassDesc& lit = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(lit.target->GetWidth(), kOutputWidth * 2);
        EXPECT_EQ(f.device->CommandsOf(GpuCommandKind::BeginPass)[1]->pass.target, nullptr);
    }

}  // namespace BECore::Tests
