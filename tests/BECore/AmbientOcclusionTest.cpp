#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Odd, so that a half size has to round
        constexpr uint32_t kOutputWidth = 321;
        constexpr uint32_t kOutputHeight = 201;

        /// A recording renderer with a device, and a scene of one cube before the camera
        struct OcclusionFixture {
            OcclusionFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
            }

            void TurnOn(AmbientOcclusionQuality quality = AmbientOcclusionQuality::Medium) {
                scene.ambientOcclusion = {.strength = 0.75f, .radius = 2.0f, .quality = quality};
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            Vector<PassDesc> Passes() const {
                Vector<PassDesc> passes;
                for (const GpuCommand* command : device->CommandsOf(GpuCommandKind::BeginPass)) {
                    passes.push_back(command->pass);
                }
                return passes;
            }

            Vector<ShaderId> DrawShaders() const {
                Vector<ShaderId> shaders;
                for (const RecordedDraw& draw : device->draws) {
                    shaders.push_back(draw.pipeline->GetDesc().shader);
                }
                return shaders;
            }

            /// The draws of the depth pass: those before the occlusion is worked out
            Vector<RecordedDraw> OccluderDraws() const {
                Vector<RecordedDraw> draws;
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().shader == PoolString(ShaderIds::ambientOcclusion)) {
                        return draws;
                    }
                    draws.push_back(draw);
                }
                ADD_FAILURE() << "no occlusion pass";
                return {};
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        Vector<GpuCommandKind> KindsOf(const RecordingGpuDevice& device) {
            Vector<GpuCommandKind> kinds;
            for (const GpuCommand& command : device.commands) {
                kinds.push_back(command.kind);
            }
            return kinds;
        }

        void ExpectSizeOf(const PassDesc& pass, uint32_t width, uint32_t height) {
            ASSERT_NE(pass.target, nullptr);
            EXPECT_EQ(pass.target->GetWidth(), width);
            EXPECT_EQ(pass.target->GetHeight(), height);
        }

    }  // namespace

    TEST(AmbientOcclusionTest, OffRecordsTheFrameOfARendererThatNeverHadItAndMakesNothing) {
        OcclusionFixture plain;
        plain.Render();

        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        const Array<AmbientOcclusionSettings, 5> off{AmbientOcclusionSettings{.strength = -1.0f}, AmbientOcclusionSettings{.strength = kNan},
                                                     AmbientOcclusionSettings{.strength = 1.0f, .radius = 0.0f}, AmbientOcclusionSettings{.strength = 1.0f, .radius = kNan},
                                                     AmbientOcclusionSettings{.strength = 1.0f, .radius = kInfinity}};
        for (const AmbientOcclusionSettings& settings : off) {
            SCOPED_TRACE(Format("strength {}, radius {}", settings.strength, settings.radius).c_str());
            OcclusionFixture f;
            f.scene.ambientOcclusion = settings;
            f.Render();

            EXPECT_EQ(KindsOf(*f.device), KindsOf(*plain.device));
            EXPECT_EQ(f.device->pipelinesCreated, plain.device->pipelinesCreated);
            EXPECT_EQ(f.device->depthTexturesCreated, plain.device->depthTexturesCreated);
            EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
        }
    }

    TEST(AmbientOcclusionTest, TheDepthPassTheOcclusionAndTheBlurComeBeforeTheLitPassWithTheCamerasValues) {
        OcclusionFixture f;
        f.scene.camera.nearPlane = 0.5f;
        f.scene.camera.farPlane = 40.0f;
        f.scene.camera.fovYRadians = 1.0f;
        f.scene.ambientOcclusion = {.strength = 3.0f, .radius = 2.0f};
        f.Render();

        const Vector<PassDesc> passes = f.Passes();
        ASSERT_EQ(passes.size(), 4u);
        const PassDesc& depthPass = passes[0];
        EXPECT_FALSE(depthPass.colorAttachment);
        ASSERT_TRUE(depthPass.depth.has_value());
        const IGpuDepthTexture* const depth = depthPass.depth->texture;
        EXPECT_EQ(depth->GetWidth(), kOutputWidth);
        EXPECT_EQ(depth->GetHeight(), kOutputHeight);
        ExpectSizeOf(passes[1], (kOutputWidth + 1) / 2, (kOutputHeight + 1) / 2);
        ExpectSizeOf(passes[2], kOutputWidth, kOutputHeight);
        ASSERT_TRUE(passes[3].depth.has_value());
        EXPECT_NE(passes[3].depth->texture, depth);
        EXPECT_EQ(passes[3].target, nullptr);

        const Vector<ShaderId> shaders{ShaderIds::shadowDepth3DInstanced, ShaderIds::ambientOcclusion, ShaderIds::ambientOcclusionBlur, ShaderIds::lit3DInstanced};
        ASSERT_EQ(f.DrawShaders(), shaders);
        const float aspect = static_cast<float>(kOutputWidth) / static_cast<float>(kOutputHeight);
        const Mat4 seen = Renderer3D::ViewProjection(f.scene.camera, aspect);
        const ShadowPassConstants from = f.device->draws[0].ConstantsAs<ShadowPassConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(std::memcmp(&from.lightViewProjection, &seen, sizeof(Mat4)), 0);

        const RecordedDraw& occlusion = f.device->draws[1];
        EXPECT_EQ(occlusion.depthTextures[0], depth);
        const AmbientOcclusionConstants constants = occlusion.ConstantsAs<AmbientOcclusionConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.camera.nearPlane, 0.5f);
        EXPECT_EQ(constants.camera.farPlane, 40.0f);
        EXPECT_FLOAT_EQ(constants.camera.tanHalfFovY, std::tan(0.5f));
        EXPECT_FLOAT_EQ(constants.camera.aspect, aspect);
        EXPECT_FLOAT_EQ(constants.camera.texelSize.x, 1.0f / static_cast<float>(kOutputWidth));
        EXPECT_FLOAT_EQ(constants.camera.texelSize.y, 1.0f / static_cast<float>(kOutputHeight));
        EXPECT_EQ(constants.radius, 2.0f);
        EXPECT_EQ(constants.strength, 1.0f);
        EXPECT_EQ(constants.targetSize.x, static_cast<float>((kOutputWidth + 1) / 2));
        EXPECT_EQ(constants.targetSize.y, static_cast<float>((kOutputHeight + 1) / 2));

        const RecordedDraw& blur = f.device->draws[2];
        EXPECT_EQ(blur.depthTextures[0], depth);
        EXPECT_EQ(blur.targetTextures[1], passes[1].target);
    }

    TEST(AmbientOcclusionTest, TheQualitySetsTheSizeTheOcclusionIsWorkedOutAtAndItsTaps) {
        float fewer = 0.0f;
        for (const AmbientOcclusionQuality quality : {AmbientOcclusionQuality::Low, AmbientOcclusionQuality::Medium, AmbientOcclusionQuality::High}) {
            SCOPED_TRACE(EnumUtils<AmbientOcclusionQuality>::ToString(quality).data());
            OcclusionFixture f;
            f.TurnOn(quality);
            f.Render();

            const bool full = quality == AmbientOcclusionQuality::High;
            const Vector<PassDesc> passes = f.Passes();
            ASSERT_EQ(passes.size(), 4u);
            ExpectSizeOf(passes[1], full ? kOutputWidth : (kOutputWidth + 1) / 2, full ? kOutputHeight : (kOutputHeight + 1) / 2);
            ExpectSizeOf(passes[2], kOutputWidth, kOutputHeight);
            const AmbientOcclusionConstants constants = f.device->draws[1].ConstantsAs<AmbientOcclusionConstants>(ConstantsSlot::Frame);
            EXPECT_EQ(constants.depthStep, full ? 1.0f : 2.0f);
            EXPECT_GT(constants.taps, fewer);
            fewer = constants.taps;
        }
    }

    TEST(AmbientOcclusionTest, WhatIsSeeThroughOrFadesByItsOwnValueIsNotInTheDepthPass) {
        OcclusionFixture f;
        Material glass;
        glass.tint.a = 128;
        // With the solid cube one run of the lit pass, which reaches into the see-through instances
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), glass, Mat4::Translation(Vec3{1.0f, 0.0f, 0.0f})});
        f.scene.instances.push_back(MeshInstance{.mesh = f.cube.Get(), .model = Mat4::Translation(Vec3{-1.0f, 0.0f, 0.0f}), .fade = 0.75f});
        f.TurnOn();
        f.Render();

        const Vector<RecordedDraw> occluders = f.OccluderDraws();
        ASSERT_EQ(occluders.size(), 1u);
        EXPECT_EQ(occluders[0].instanceCount, 1u);
        const InstanceData drawn = occluders[0].InstanceAs<InstanceData>(0);
        EXPECT_EQ(drawn.tint.w, 1.0f);
        EXPECT_EQ(drawn.pbr.w, 0.0f);
    }

    TEST(AmbientOcclusionTest, ACutoutAndASetOccludeAsTheyCastAShadowAndASeeThroughSetDoesNot) {
        OcclusionFixture f;
        const uint8_t texel[4] = {255, 255, 255, 255};
        Material leaf;
        leaf.texture = f.renderer.CreateTexture(texel, 1, 1);
        leaf.alphaCutoff = 0.5f;
        f.scene.instances[0].material = leaf;

        const InstanceData data = InstanceBatches::MakeData(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
        const IntrusivePtr<IGpuBuffer> buffer = f.device->CreateBuffer({BufferUsage::Vertex, sizeof(data), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
        const InstanceGroup group{Aabb{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}}, 0, 1, 0.0f, 1.0f};
        Material glass;
        glass.tint.a = 128;
        f.scene.instanceSets.push_back(InstanceSet{f.cube.Get(), Material{}, buffer.Get(), {&group, 1}});
        f.scene.instanceSets.push_back(InstanceSet{f.cube.Get(), glass, buffer.Get(), {&group, 1}});
        f.scene.wind.strength = 1.0f;
        f.TurnOn();
        f.Render();

        const Vector<RecordedDraw> occluders = f.OccluderDraws();
        ASSERT_EQ(occluders.size(), 2u);
        EXPECT_EQ(occluders[0].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DCutoutInstanced);
        EXPECT_EQ(occluders[0].textures[0], leaf.texture.Get());
        EXPECT_EQ(occluders[1].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DWindInstanced);
        EXPECT_EQ(occluders[1].instanceBuffer, buffer.Get());
    }

    TEST(AmbientOcclusionTest, TurnedOffAgainItLetsGoOfWhatItMade) {
        OcclusionFixture f;
        f.Render();
        const Vector<GpuCommandKind> without = KindsOf(*f.device);
        f.TurnOn();
        f.Render();
        const uint32_t pipelines = f.device->pipelinesCreated;
        const uint32_t depthTextures = f.device->depthTexturesCreated;
        const uint32_t targets = f.renderer.colorTargetsMade;
        f.Render();
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
        EXPECT_EQ(f.device->depthTexturesCreated, depthTextures);
        EXPECT_EQ(f.renderer.colorTargetsMade, targets);

        f.scene.ambientOcclusion.strength = 0.0f;
        f.Render();
        EXPECT_EQ(KindsOf(*f.device), without);

        f.TurnOn();
        f.Render();
        EXPECT_EQ(f.device->pipelinesCreated, pipelines + 2);  // the depth pipeline is the shadow map's and stays
        EXPECT_EQ(f.device->depthTexturesCreated, depthTextures + 1);
        EXPECT_EQ(f.renderer.colorTargetsMade, 2 * targets);
    }

    TEST(AmbientOcclusionTest, AResizeAndAnotherRenderScaleMakeTheTexturesAtThePicturesSize) {
        OcclusionFixture f;
        f.TurnOn(AmbientOcclusionQuality::High);
        f.Render();

        f.renderer.width = static_cast<float>(2 * kOutputWidth);
        f.Render();
        Vector<PassDesc> passes = f.Passes();
        ASSERT_EQ(passes.size(), 4u);
        EXPECT_EQ(Require(passes[0].depth).texture->GetWidth(), 2 * kOutputWidth);
        ExpectSizeOf(passes[1], 2 * kOutputWidth, kOutputHeight);
        ExpectSizeOf(passes[2], 2 * kOutputWidth, kOutputHeight);

        f.scene.renderScale = 0.5f;
        f.Render();
        passes = f.Passes();
        ASSERT_EQ(passes.size(), 5u);  // the upscale comes last
        EXPECT_EQ(Require(passes[0].depth).texture->GetWidth(), kOutputWidth);
        ExpectSizeOf(passes[2], kOutputWidth, (kOutputHeight + 1) / 2);
        const AmbientOcclusionConstants constants = f.device->draws[1].ConstantsAs<AmbientOcclusionConstants>(ConstantsSlot::Frame);
        // The aspect stays the output's, whatever the scaled sides round to
        EXPECT_FLOAT_EQ(constants.camera.aspect, static_cast<float>(2 * kOutputWidth) / static_cast<float>(kOutputHeight));
    }

    TEST(AmbientOcclusionTest, ARefusedPipelineOrTargetLeavesThePictureWithoutItAndWarnsOnce) {
        struct Case {
            const char* name;
            ShaderId refused;
            uint32_t targets;
        };
        constexpr uint32_t kAny = 100;
        const Array<Case, 4> cases{Case{"occlusion", ShaderIds::ambientOcclusion, kAny}, Case{"blur", ShaderIds::ambientOcclusionBlur, kAny}, Case{"depth", ShaderIds::shadowDepth3DInstanced, kAny},
                                   Case{"target", ShaderIds::sky, 1}};
        for (const Case& test : cases) {
            SCOPED_TRACE(test.name);
            OcclusionFixture f;
            f.device->refusePipeline = [refused = PoolString(test.refused)](const PipelineDesc& desc) { return desc.shader == refused; };
            f.renderer.colorTargetLimit = test.targets;
            f.TurnOn();
            LogRecorder log;

            f.Render();
            f.Render();

            EXPECT_EQ(f.Passes().size(), 1u);
            EXPECT_EQ(f.DrawShaders(), (Vector<ShaderId>{ShaderIds::lit3DInstanced}));
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "ambient occlusion"}), 1u);
        }
    }

    TEST(AmbientOcclusionTest, ASceneOfBillboardsAloneRunsNothingOfIt) {
        OcclusionFixture f;
        const Array<Billboard, 1> spark{Billboard{}};
        f.scene.instances.clear();
        f.scene.billboardGroups.push_back(BillboardGroup{{spark.data(), spark.size()}});
        f.TurnOn();
        f.Render();

        EXPECT_EQ(f.Passes().size(), 1u);
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
        EXPECT_EQ(f.device->depthTexturesCreated, 1u);
    }

}  // namespace BECore::Tests
