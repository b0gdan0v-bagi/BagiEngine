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
        constexpr Color kOpaque{255, 255, 255, 255};
        constexpr Color kTranslucent{255, 255, 255, 128};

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

            /// A cube at @p z that keeps the list order, or an opaque one; the default camera looks from z = 5 toward -z
            void AddCubeAt(float z, Color tint = kTranslucent, float x = 0.0f) {
                scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, tint}, Mat4::Translation(Vec3{x, 0.0f, z})});
            }

            /// One billboard a z, all in the billboards of one group
            void SetBillboards(std::initializer_list<float> places) {
                billboards.clear();
                for (const float z : places) {
                    billboards.push_back(Billboard{.position = Vec3{0.0f, 0.0f, z}});
                }
            }

            /// What the lit pass drew, instance by instance, in order
            Vector<String> Drawn() const {
                Vector<String> drawn;
                for (const RecordedDraw& draw : device->draws) {
                    const bool billboard = draw.pipeline->GetDesc().shader == ShaderIds::particle3D;
                    for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                        const float z = billboard ? draw.InstanceAs<BillboardInstance>(i).placement.z : (draw.InstanceAs<InstanceData>(i).model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).z;
                        drawn.push_back(Format("{} {}", billboard ? "smoke" : "mesh", static_cast<int>(z)));
                    }
                }
                return drawn;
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

    TEST(Renderer3DParticleTest, ALitGroupIsSaidToBeSoInTheConstantsOfItsOwnDraw) {
        ParticleFixture f;
        f.AddGroup(f.smoke.Get());
        f.AddGroup(f.smoke.Get());
        f.scene.billboardGroups.back().lit = true;
        f.Render();

        const Vector<const RecordedDraw*> draws = f.BillboardDraws();
        ASSERT_EQ(draws.size(), 2u);
        EXPECT_EQ(draws[0]->ConstantsAs<BillboardDrawConstants>(ConstantsSlot::Draw).lighting.x, 0.0f);
        EXPECT_EQ(draws[1]->ConstantsAs<BillboardDrawConstants>(ConstantsSlot::Draw).lighting.x, 1.0f);
    }

    TEST(Renderer3DParticleTest, LitBillboardsAloneHaveThePicturesLocalLightsChosen) {
        ParticleFixture f;
        f.AddGroup();
        f.scene.localLights.push_back(LocalLight{.position = Vec3{0.0f, 0.0f, 1.0f}});
        f.Render();

        ASSERT_EQ(f.BillboardDraws().size(), 1u);
        EXPECT_EQ(f.BillboardDraws().front()->ConstantsAs<BillboardDrawConstants>(ConstantsSlot::Draw).lighting.y, 0.0f) << "nothing takes light";
        EXPECT_EQ(f.renderer.TakeRenderCounters().localLights, 0u);

        f.scene.billboardGroups.back().lit = true;
        f.Render();

        ASSERT_EQ(f.BillboardDraws().size(), 1u);
        const RecordedDraw& draw = *f.BillboardDraws().front();
        EXPECT_EQ(draw.ConstantsAs<BillboardDrawConstants>(ConstantsSlot::Draw).lighting.y, 1.0f);
        EXPECT_EQ(draw.ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame).localLights[0].positionRange.z, 1.0f);
        EXPECT_EQ(f.renderer.TakeRenderCounters().localLights, 1u);
    }

    TEST(Renderer3DParticleTest, WhatTheFogDoesToADrawFollowsItsBlendMode) {
        ParticleFixture f;
        f.AddGroup();
        f.AddGroup(nullptr, BlendMode::Add);
        f.AddGroup(nullptr, BlendMode::Multiply);
        f.scene.fog = Fog3D{.density = 0.5f};
        f.Render();

        const Vector<const RecordedDraw*> draws = f.BillboardDraws();
        ASSERT_EQ(draws.size(), 3u);
        for (const RecordedDraw* draw : draws) {
            EXPECT_EQ(draw->ConstantsAs<BillboardDrawConstants>(ConstantsSlot::Draw).fogShares, BillboardFogShares(draw->pipeline->GetDesc().blend));
        }
        EXPECT_EQ(draws.front()->ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame).fogColor.w, 0.5f);
    }

    TEST(Renderer3DParticleTest, BillboardsGoBehindBetweenAndInFrontOfTranslucentMeshes) {
        ParticleFixture f;
        f.AddCubeAt(0.0f);
        f.AddCubeAt(2.0f);
        f.SetBillboards({3.0f, -1.0f, 1.0f});
        f.AddGroup(f.smoke.Get());
        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"smoke -1", "mesh 0", "smoke 1", "mesh 2", "smoke 3"}));
        // A mesh cut off from its batch has its own state again, not what the billboards left
        for (const RecordedDraw& draw : f.device->draws) {
            if (draw.pipeline->GetDesc().shader != ShaderIds::particle3D) {
                EXPECT_EQ(draw.pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
                EXPECT_NE(draw.textures[0], f.smoke.Get());
                EXPECT_EQ(draw.constants[static_cast<size_t>(ConstantsSlot::Draw)].size(), 0u);
            }
        }
    }

    TEST(Renderer3DParticleTest, TranslucentMeshesKeepTheirListOrderWhateverTheirDepths) {
        ParticleFixture f;
        f.AddCubeAt(2.0f);
        f.AddCubeAt(0.0f);
        // The one at z = 1 is nearer than the second mesh and farther than the first, which comes first in the list
        f.SetBillboards({1.0f, 3.0f, -1.0f});
        f.AddGroup();
        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"smoke -1", "smoke 1", "mesh 2", "mesh 0", "smoke 3"}));
        EXPECT_EQ(f.device->draws.size(), 3u) << "the meshes are still one draw";
    }

    TEST(Renderer3DParticleTest, ABillboardFartherThanAnOpaqueAndATranslucentMeshOfOneBatchIsBetweenThem) {
        ParticleFixture f;
        f.AddCubeAt(-3.0f, kOpaque);
        f.AddCubeAt(0.0f);
        f.SetBillboards({-1.0f});
        f.AddGroup();
        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"mesh -3", "smoke -1", "mesh 0"}));
    }

    TEST(Renderer3DParticleTest, ATranslucentMeshThatIsCulledCutsNothing) {
        ParticleFixture f;
        f.AddCubeAt(2.0f, kTranslucent, 100.0f);
        f.AddCubeAt(0.0f);
        f.SetBillboards({1.0f, -1.0f});
        f.AddGroup();
        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"smoke -1", "mesh 0", "smoke 1"}));
    }

    TEST(Renderer3DParticleTest, WithoutCullingTheDepthOfAMeshIsStillThatOfItsBox) {
        ParticleFixture f;
        f.renderer3D.SetCullingEnabled(false);
        f.AddCubeAt(0.0f);
        f.SetBillboards({1.0f, -1.0f});
        f.AddGroup();
        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"smoke -1", "mesh 0", "smoke 1"}));
    }

    TEST(Renderer3DParticleTest, BillboardsOfSeveralTexturesAreCutByAMeshToo) {
        ParticleFixture f;
        const Array<uint8_t, 4> pixel = {4, 3, 2, 1};
        const IntrusivePtr<ITexture> spark = f.renderer.CreateTexture(pixel.data(), 1, 1);
        f.AddCubeAt(0.0f);
        f.SetBillboards({-3.0f, 1.0f});
        f.AddGroup(f.smoke.Get());
        const Array<Billboard, 2> sparks{Billboard{.position = Vec3{0.0f, 0.0f, -2.0f}}, Billboard{.position = Vec3{0.0f, 0.0f, 2.0f}}};
        f.scene.billboardGroups.push_back(BillboardGroup{{sparks.data(), sparks.size()}, spark.Get()});
        f.Render();

        EXPECT_EQ(f.Drawn(), (Vector<String>{"smoke -3", "smoke -2", "mesh 0", "smoke 1", "smoke 2"}));
        const Vector<const RecordedDraw*> draws = f.BillboardDraws();
        ASSERT_EQ(draws.size(), 4u);
        EXPECT_EQ(draws[0]->textures[0], f.smoke.Get());
        EXPECT_EQ(draws[1]->textures[0], spark.Get());
        EXPECT_EQ(draws[2]->textures[0], f.smoke.Get());
        EXPECT_EQ(draws[3]->textures[0], spark.Get());
    }

}  // namespace BECore::Tests
