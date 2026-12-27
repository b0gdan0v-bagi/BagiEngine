#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 640;
        constexpr uint32_t kOutputHeight = 480;
        // Against the camera of a Camera3D, which looks from (0, 0, 5) at the origin: each thing is told apart by where it is along X
        constexpr float kReceiverX = 0.0f;
        constexpr float kRefuserX = 1.0f;
        constexpr float kSeeThroughX = -1.0f;
        constexpr float kReceivingSetX = 2.0f;
        constexpr float kRefusingSetX = -2.0f;
        constexpr Color kSeeThrough{255, 255, 255, 128};

        /// A scene of one cube that takes decals and one decal over it
        struct DecalFixture {
            DecalFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                picture = renderer.CreateTexture(pixel.data(), 1, 1);
                scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
                AddCube(kReceiverX);
                Decal decal;
                decal.material.texture = picture;
                scene.decals.push_back(decal);
            }

            MeshInstance& AddCube(float x, Color tint = {255, 255, 255, 255}) {
                scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, tint}, Mat4::Translation(Vec3{x, 0.0f, 0.0f})});
                return scene.instances.back();
            }

            void AddSet(float x, bool receives) {
                const InstanceData data = InstanceBatches::MakeData(MeshInstance{cube.Get(), Material{}, Mat4::Translation(Vec3{x, 0.0f, 0.0f})});
                buffers.push_back(device->CreateBuffer({BufferUsage::Vertex, sizeof(InstanceData), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(InstanceData)}));
                const Vec3 half{0.5f, 0.5f, 0.5f};
                groups[scene.instanceSets.size()] = InstanceGroup{Aabb{Vec3{x, 0.0f, 0.0f} - half, Vec3{x, 0.0f, 0.0f} + half}, 0, 1};
                InstanceSet set{cube.Get(), Material{}, buffers.back().Get(), {&groups[scene.instanceSets.size()], 1}};
                set.receiveDecals = receives;
                scene.instanceSets.push_back(set);
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// The draws of the passes with a colour target, each as what it is and where along X
            Vector<String> Drawn() const {
                Vector<String> drawn;
                for (const RecordedDraw& draw : device->draws) {
                    const PipelineDesc& desc = draw.pipeline->GetDesc();
                    if (!desc.colorAttachment) {
                        continue;
                    }
                    if (desc.shader == ShaderIds::decal3D || desc.shader == ShaderIds::decal3DShadowed) {
                        drawn.push_back(Format("{} decals", draw.instanceCount));
                    } else if (desc.shader == ShaderIds::particle3D) {
                        drawn.push_back(String("billboard"));
                    } else {
                        const int x = static_cast<int>(std::lround((draw.InstanceAs<InstanceData>(0).model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x));
                        drawn.push_back(Format("{} {}", draw.instanceBuffer != nullptr ? "set" : "mesh", x));
                    }
                }
                return drawn;
            }

            Vector<const GpuCommand*> Passes() const {
                return device->CommandsOf(GpuCommandKind::BeginPass);
            }

            const RecordedDraw& DecalDraw() const {
                for (const RecordedDraw& draw : device->draws) {
                    const ShaderId shader = draw.pipeline->GetDesc().shader;
                    if (shader == ShaderIds::decal3D || shader == ShaderIds::decal3DShadowed) {
                        return draw;
                    }
                }
                ADD_FAILURE() << "no draw of the decals";
                return Back(device->draws);
            }

            Vector<GpuCommandKind> Kinds() const {
                Vector<GpuCommandKind> kinds;
                for (const GpuCommand& command : device->commands) {
                    kinds.push_back(command.kind);
                }
                return kinds;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<ITexture> picture;
            Vector<IntrusivePtr<IGpuBuffer>> buffers;
            Array<InstanceGroup, 2> groups{};
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DDecalTest, TheDecalsLieBetweenWhatTakesThemAndEverythingElse) {
        DecalFixture f;
        f.AddCube(kRefuserX).receiveDecals = false;
        f.AddCube(kSeeThroughX, kSeeThrough);
        f.AddSet(kReceivingSetX, true);
        f.AddSet(kRefusingSetX, false);
        // Nearer than the see-through cube, so drawn after it
        const Array<Billboard, 1> smoke{Billboard{.position = Vec3{0.0f, 0.0f, 2.0f}}};
        f.scene.billboardGroups.push_back(BillboardGroup{{smoke.data(), smoke.size()}});

        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"set 2", "mesh 0", "1 decals", "set -2", "mesh 1", "mesh -1", "billboard"}));
        const auto passes = f.Passes();
        ASSERT_EQ(passes.size(), 3u);
        const PassDesc& receivers = passes[0]->pass;
        const PassDesc& laid = passes[1]->pass;
        const PassDesc& rest = passes[2]->pass;
        ASSERT_TRUE(receivers.depth.has_value());
        EXPECT_EQ(laid.colorLoadOp, PassLoadOp::Load);
        EXPECT_FALSE(laid.depth.has_value());
        EXPECT_EQ(rest.colorLoadOp, PassLoadOp::Load);
        ASSERT_TRUE(rest.depth.has_value());
        EXPECT_EQ(rest.depth->loadOp, PassLoadOp::Load);
        EXPECT_EQ(rest.depth->texture, receivers.depth->texture);

        const RecordedDraw& decal = f.DecalDraw();
        EXPECT_EQ(decal.depthTextures[0], receivers.depth->texture);
        EXPECT_EQ(decal.textures[1], f.picture.Get());
        // The environment's slot without a shadow map, the white texture standing in
        EXPECT_EQ(decal.samplings[4].wrap, (TextureWrapping{TextureWrap::Repeat, TextureWrap::Clamp}));
        const DecalDrawConstants constants = decal.ConstantsAs<DecalDrawConstants>(ConstantsSlot::Draw);
        EXPECT_FLOAT_EQ(constants.camera.texelSize.x, 1.0f / kOutputWidth);
        EXPECT_FLOAT_EQ(constants.camera.texelSize.y, 1.0f / kOutputHeight);
        EXPECT_EQ(constants.blending.x, 1.0f);
    }

    TEST(Renderer3DDecalTest, TheShadowMapIsBoundForTheDecalsAndAgainForWhatFollowsThem) {
        DecalFixture f;
        f.scene.light.shadow = DirectionalShadow{.radius = 4.0f, .resolution = 256};
        f.AddCube(kRefuserX).receiveDecals = false;

        f.Render();

        const auto passes = f.Passes();
        ASSERT_EQ(passes.size(), 4u);
        const IGpuDepthTexture* const shadowMap = passes[0]->pass.depth->texture;
        const RecordedDraw& decal = f.DecalDraw();
        EXPECT_EQ(decal.pipeline->GetDesc().shader, ShaderIds::decal3DShadowed);
        EXPECT_EQ(decal.depthTextures[4], shadowMap);
        const RecordedDraw& refuser = Back(f.device->draws);
        EXPECT_EQ(refuser.depthTextures[1], shadowMap);
        EXPECT_EQ(refuser.constants[static_cast<size_t>(ConstantsSlot::Frame)].size(), sizeof(LitFrameConstants));
    }

    TEST(Renderer3DDecalTest, ADecalNothingShowsLeavesTheCommandsOfAPictureWithoutDecals) {
        DecalFixture f;
        f.AddCube(kRefuserX).receiveDecals = false;
        f.scene.decals.clear();
        f.Render();
        f.Render();
        const Vector<GpuCommandKind> without = f.Kinds();
        const Vector<String> drawn = f.Drawn();
        ASSERT_EQ(f.Passes().size(), 1u);

        Decal away;
        away.model = Mat4::Translation(Vec3{100.0f, 0.0f, 0.0f});
        f.scene.decals.push_back(away);
        f.Render();

        EXPECT_EQ(f.Kinds(), without);
        EXPECT_EQ(f.Drawn(), drawn);

        // In view, with nothing that takes it
        f.scene.decals[0].model = Mat4::Identity();
        f.scene.instances[0].receiveDecals = false;
        f.Render();

        EXPECT_EQ(f.Kinds(), without);
        EXPECT_EQ(f.Drawn(), drawn);
    }

    TEST(Renderer3DDecalTest, TheDecalsAreLaidOnTheTargetOfTheLitPassWithAnyPostAndScale) {
        for (const Tonemap tonemap : {Tonemap::None, Tonemap::Aces}) {
            for (const float scale : {1.0f, 0.5f}) {
                SCOPED_TRACE(Format("tonemap {} scale {}", EnumUtils<Tonemap>::ToString(tonemap), scale).c_str());
                DecalFixture f;
                f.scene.post.tonemap = tonemap;
                f.scene.renderScale = scale;

                f.Render();

                const auto passes = f.Passes();
                ASSERT_GE(passes.size(), 3u);
                EXPECT_EQ(passes[1]->pass.target, passes[0]->pass.target);
                EXPECT_EQ(passes[2]->pass.target, passes[0]->pass.target);
                const RecordedDraw& decal = f.DecalDraw();
                EXPECT_EQ(decal.pipeline->GetDesc().colorFormat, tonemap == Tonemap::None ? ColorFormat::Output : ColorFormat::Rgba16Float);
                EXPECT_FLOAT_EQ(decal.ConstantsAs<DecalDrawConstants>(ConstantsSlot::Draw).camera.texelSize.x, 1.0f / (kOutputWidth * scale));
            }
        }
    }

    TEST(Renderer3DDecalTest, ADecalTakesLocalLightsWhereOnlySetsAreInView) {
        DecalFixture f;
        f.scene.instances.clear();
        f.AddSet(kReceiverX, true);
        f.scene.localLights.push_back(LocalLight{.position = Vec3{0.0f, 1.0f, 0.0f}, .range = 3.0f});

        f.Render();

        EXPECT_EQ(f.DecalDraw().InstanceAs<DecalInstanceData>(0).extra.x, 1.0f);
    }

    TEST(Renderer3DDecalTest, ARefusedPipelineLeavesThePictureWithoutDecalsAndSaysSoOnce) {
        DecalFixture f;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::decal3D; };
        LogRecorder log;

        f.Render();
        f.Render();

        EXPECT_EQ(f.Passes().size(), 1u);
        EXPECT_EQ(f.Drawn(), (Vector<String>{"mesh 0"}));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "decals"}), 1u);
    }

    TEST(Renderer3DDecalTest, ASteadyPictureWithDecalsAllocatesNothing) {
        DecalFixture f;
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        f.cube = Mesh::Create(*quiet, MakeUnitCube(), "cube"_intern);
        f.scene.instances[0].mesh = f.cube.Get();
        f.AddCube(kRefuserX).receiveDecals = false;
        const auto picture = [&f] {
            f.scene.camera.position.x += 0.01f;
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
