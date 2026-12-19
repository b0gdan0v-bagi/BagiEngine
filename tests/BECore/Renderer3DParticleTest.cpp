#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <algorithm>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;
        constexpr float kTolerance = 1e-5f;

        struct ParticleFixture {
            ParticleFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                smoke = renderer.CreateTexture(pixel.data(), 1, 1);
                billboards.push_back(Billboard{.position = Vec3{0.0f, 1.0f, 0.0f}, .size = Vec2{2.0f, 3.0f}, .rotation = 30.0f, .color = Color{10, 20, 30, 40}});
            }

            void AddCube() {
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
            }

            void AddGroup(ITexture* texture = nullptr, BlendMode blend = BlendMode::Alpha) {
                scene.billboardGroups.push_back(BillboardGroup{{billboards.data(), billboards.size()}, texture, blend});
            }

            void Render() {
                device->draws.clear();
                device->commands.clear();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << (device->errors.empty() ? "" : device->errors.front().c_str());
            }

            Vector<PassDesc> Passes() const {
                Vector<PassDesc> passes;
                for (const GpuCommand& command : device->commands) {
                    if (command.kind == GpuCommandKind::BeginPass) {
                        passes.push_back(command.pass);
                    }
                }
                return passes;
            }

            Vector<const RecordedDraw*> BillboardDraws() const {
                Vector<const RecordedDraw*> draws;
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().shader == ShaderIds::particle3D) {
                        draws.push_back(&draw);
                    }
                }
                return draws;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<ITexture> smoke;
            Vector<Billboard> billboards;
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DParticleTest, BillboardsAreDrawnAfterTheMeshesTestingDepthAndNotWritingIt) {
        ParticleFixture f;
        f.AddCube();
        f.AddGroup(f.smoke.Get(), BlendMode::Add);
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws.front().pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        const RecordedDraw& draw = f.device->draws.back();
        const PipelineDesc& desc = draw.pipeline->GetDesc();
        EXPECT_EQ(desc.shader, ShaderIds::particle3D);
        EXPECT_TRUE(desc.depthTest);
        EXPECT_FALSE(desc.depthWrite);
        EXPECT_EQ(desc.cullMode, CullMode::None);
        EXPECT_EQ(desc.blend, BlendMode::Add);
        EXPECT_EQ(draw.textures[0], f.smoke.Get());
        EXPECT_EQ(draw.indexCount, 6u);
        EXPECT_EQ(draw.instanceCount, 1u);
        EXPECT_EQ(f.Passes().size(), 1u);
    }

    TEST(Renderer3DParticleTest, ABillboardIsAnInstanceLaidOutAlongTheCamerasRightAndUp) {
        ParticleFixture f;
        f.AddGroup();
        f.scene.camera.position = Vec3{5.0f, 0.0f, 0.0f};
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 1u);
        const RecordedDraw& draw = f.device->draws.front();
        const BillboardInstance instance = draw.InstanceAs<BillboardInstance>(0);
        EXPECT_EQ(instance.placement, (Vec4{0.0f, 1.0f, 0.0f, 30.0f}));
        EXPECT_EQ(instance.size, (Vec2{2.0f, 3.0f}));
        EXPECT_TRUE(ColorsEqual(instance.color, Color{10, 20, 30, 40}));
        // Looking down the -x axis, the right of the picture is -z
        const BillboardDrawConstants basis = draw.ConstantsAs<BillboardDrawConstants>(ConstantsSlot::Draw);
        EXPECT_NEAR(basis.cameraRight.z, -1.0f, kTolerance);
        EXPECT_NEAR(basis.cameraUp.y, 1.0f, kTolerance);
        const Mat4 viewProjection = draw.ConstantsAs<Mat4>(ConstantsSlot::Frame);
        EXPECT_EQ(viewProjection, Renderer3D::ViewProjection(f.scene.camera, static_cast<float>(kOutputWidth) / kOutputHeight));
        // No texture is the white one
        EXPECT_NE(draw.textures[0], nullptr);
    }

    TEST(Renderer3DParticleTest, ASceneOfBillboardsAloneHasOnePassAndNoShadowMap) {
        ParticleFixture f;
        f.AddGroup();
        f.scene.light.shadow = DirectionalShadow{};
        f.Render();

        const Vector<PassDesc> passes = f.Passes();
        ASSERT_EQ(passes.size(), 1u);
        EXPECT_TRUE(passes.front().colorAttachment);
        ASSERT_TRUE(passes.front().depth.has_value());
        EXPECT_EQ(f.BillboardDraws().size(), 1u);
    }

    TEST(Renderer3DParticleTest, AGroupWithoutABillboardIsNothingToDraw) {
        ParticleFixture f;
        f.scene.billboardGroups.push_back(BillboardGroup{});
        f.Render();

        EXPECT_TRUE(f.device->commands.empty());
    }

    TEST(Renderer3DParticleTest, WithATonemapTheBillboardPipelineIsOfTheFloatTarget) {
        ParticleFixture f;
        f.AddGroup();
        f.scene.post.tonemap = Tonemap::Aces;
        f.Render();

        const Vector<const RecordedDraw*> draws = f.BillboardDraws();
        ASSERT_EQ(draws.size(), 1u);
        EXPECT_EQ(draws.front()->pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float);
    }

    TEST(Renderer3DParticleTest, APipelineIsMadeOnceForABlendMode) {
        ParticleFixture f;
        f.AddGroup(f.smoke.Get());
        f.AddGroup(nullptr, BlendMode::Add);
        f.Render();
        const size_t made = f.device->pipelinesCreated;
        const size_t buffers = f.device->buffersCreated;
        f.Render();

        EXPECT_EQ(made, 2u);
        EXPECT_EQ(f.device->pipelinesCreated, made);
        EXPECT_EQ(f.device->buffersCreated, buffers);
        EXPECT_EQ(f.BillboardDraws().size(), 2u);
    }

}  // namespace BECore::Tests
