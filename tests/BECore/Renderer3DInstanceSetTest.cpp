#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 640;
        constexpr uint32_t kOutputHeight = 480;
        constexpr uint32_t kShadowResolution = 256;
        constexpr uint32_t kPerGroup = 2;
        // Against the camera of a Camera3D, which looks from (0, 0, 5) at the origin
        constexpr Vec3 kLeft{-1.5f, 0.0f, 0.0f};
        constexpr Vec3 kRight{1.5f, 0.0f, 0.0f};
        constexpr Vec3 kFarAside{100.0f, 0.0f, 0.0f};
        constexpr float kBend = 0.5f;
        constexpr float kSway = 0.5f;

        DirectionalShadow TestShadow() {
            return DirectionalShadow{.radius = 4.0f, .resolution = kShadowResolution};
        }

        struct SetFixture {
            SetFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
            }

            /// Adds the one set of the scene: a group of kPerGroup cubes at each of @p places, which the wind bends when @p sway is above 0
            InstanceSet& AddSet(std::initializer_list<Vec3> places, Material material = {}, float sway = 0.0f) {
                Vector<InstanceData> data;
                for (const Vec3& place : places) {
                    const Vec3 half{0.5f, 0.5f, 0.5f};
                    groups.push_back(InstanceGroup{Aabb{place - half, place + half}, static_cast<uint32_t>(data.size()), kPerGroup, 0.0f, sway});
                    for (uint32_t i = 0; i < kPerGroup; ++i) {
                        data.push_back(InstanceBatches::MakeData(MeshInstance{cube.Get(), material, Mat4::Translation(place)}));
                        InstanceBatches::Bend(data.back(), sway > 0.0f ? kBend : 0.0f, place - Vec3{0.0f, half.y, 0.0f}, 0.0f);
                    }
                }
                const uint32_t bytes = static_cast<uint32_t>(data.size() * sizeof(InstanceData));
                buffer = device->CreateBuffer({BufferUsage::Vertex, bytes, {}}, {reinterpret_cast<const std::byte*>(data.data()), bytes});
                scene.instanceSets.push_back(InstanceSet{cube.Get(), std::move(material), buffer.Get(), {groups.data(), groups.size()}, 1.0f, 100.0f});
                return scene.instanceSets[0];
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            Vector<ShaderId> DrawShaders() const {
                Vector<ShaderId> shaders;
                for (const RecordedDraw& draw : device->draws) {
                    shaders.push_back(draw.pipeline->GetDesc().shader);
                }
                return shaders;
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
            IntrusivePtr<IGpuBuffer> buffer;
            Vector<InstanceGroup> groups;
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DInstanceSetTest, AGroupIsOneDrawFromTheSetsBufferBeforeTheInstancesOfTheList) {
        SetFixture f;
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
        f.AddSet({kLeft, kRight});
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 3u);
        for (size_t i = 0; i < 2; ++i) {
            SCOPED_TRACE(i);
            const RecordedDraw& draw = f.device->draws[i];
            EXPECT_EQ(draw.instanceBuffer, f.buffer.Get());
            EXPECT_EQ(draw.firstInstance, i * kPerGroup);
            EXPECT_EQ(draw.instanceCount, kPerGroup);
            // Drawn as an instance of the list with the same material
            EXPECT_EQ(draw.pipeline, f.device->draws[2].pipeline);
            EXPECT_EQ(draw.textures, f.device->draws[2].textures);
        }
        EXPECT_EQ(f.device->draws[2].instanceBuffer, nullptr);
        EXPECT_EQ(f.renderer.TakeRenderCounters().groupedInstances, 2 * kPerGroup);
    }

    TEST(Renderer3DInstanceSetTest, ASceneOfSetsAloneIsDrawnInBothPassesAndAnUnchangedFrameWritesNothing) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.AddSet({kLeft, kRight});
        f.Render();

        const ShaderId shadow = ShaderIds::shadowDepth3DInstanced;
        const ShaderId lit = ShaderIds::lit3DShadowedInstanced;
        EXPECT_EQ(f.DrawShaders(), (Vector<ShaderId>{shadow, shadow, lit, lit}));
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::BeginPass), 2u);
        EXPECT_EQ(f.device->draws[2].depthTextures[1], f.device->commands.front().pass.depth->texture);

        const uint32_t buffers = f.device->buffersCreated;
        const uint32_t pipelines = f.device->pipelinesCreated;
        f.Render();

        EXPECT_EQ(f.device->draws.size(), 4u);
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameInstances), 0u);
        EXPECT_EQ(f.device->buffersCreated, buffers);
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
    }

    TEST(Renderer3DInstanceSetTest, ASetThatCannotBeDrawnChangesNothingOfWhatIsRecorded) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), Material{}, Mat4::Identity()});
        f.Render();
        f.Render();
        const Vector<GpuCommandKind> without = f.Kinds();

        f.scene.instanceSets.push_back(InstanceSet{f.cube.Get()});
        f.Render();

        EXPECT_EQ(f.Kinds(), without);
    }

    TEST(Renderer3DInstanceSetTest, ASurfaceMaterialTakesItsPipelineAndShadowVariant) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.AddSet({kLeft}, Material{.doubleSided = true});
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.DrawShaders(), (Vector<ShaderId>{ShaderIds::shadowDepth3DInstanced, ShaderIds::lit3DSurfaceShadowedInstanced}));
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().cullMode, CullMode::None);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().cullMode, CullMode::None);
    }

    TEST(Renderer3DInstanceSetTest, ASwayingSetCastsWithTheDepthShaderOfTheWindWhileTheWindBlows) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.AddSet({kLeft}, Material{}, kSway);
        f.scene.wind.strength = 1.0f;
        f.scene.wind.time = 3.0;
        f.Render();

        ASSERT_EQ(f.DrawShaders(), (Vector<ShaderId>{ShaderIds::shadowDepth3DWindInstanced, ShaderIds::lit3DShadowedInstanced}));
        const WindConstants wind = MakeWindConstants(f.scene.wind);
        const auto shadow = f.device->draws[0].ConstantsAs<ShadowPassWindConstants>(ConstantsSlot::Frame);
        const auto lit = f.device->draws[1].ConstantsAs<LitFrameConstants>(ConstantsSlot::Frame);
        for (const Vec4* const written : {&shadow.wind, &lit.wind}) {
            EXPECT_EQ(std::memcmp(written, &wind.wind, sizeof(Vec4)), 0);
        }
        for (const Vec4* const written : {&shadow.windPhase, &lit.windPhase}) {
            EXPECT_EQ(std::memcmp(written, &wind.windPhase, sizeof(Vec4)), 0);
        }

        // A still wind, and a set of which nothing bends, take the pipelines of a scene without wind
        const Vector<ShaderId> still{ShaderIds::shadowDepth3DInstanced, ShaderIds::lit3DShadowedInstanced};
        f.scene.wind.strength = 0.0f;
        f.Render();
        EXPECT_EQ(f.DrawShaders(), still);

        f.scene.wind.strength = 1.0f;
        f.groups[0].sway = 0.0f;
        f.Render();
        EXPECT_EQ(f.DrawShaders(), still);
    }

    TEST(Renderer3DInstanceSetTest, ASwayingSetOfTwoSidesCastsFromBothInTheWind) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.AddSet({kLeft}, Material{.doubleSided = true}, kSway);
        f.scene.wind.strength = 1.0f;
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DWindInstanced);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().cullMode, CullMode::None);
    }

    TEST(Renderer3DInstanceSetTest, WhatIsLeftOutIsCountedAndAThinnedOutSetStillOpensThePasses) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        InstanceSet& set = f.AddSet({kLeft, kFarAside});
        f.Render();

        RenderCounters counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.groupedInstances, kPerGroup);
        EXPECT_EQ(counted.culledInstances, kPerGroup);
        EXPECT_EQ(counted.culledShadowInstances, kPerGroup);

        set.density = 0.0f;
        f.Render();

        EXPECT_TRUE(f.device->draws.empty());
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::BeginPass), 2u);
        counted = f.renderer.TakeRenderCounters();
        EXPECT_EQ(counted.groupedInstances, 0u);
        EXPECT_EQ(counted.culledInstances, 0u);
        EXPECT_EQ(counted.culledShadowInstances, 0u);
    }

    TEST(Renderer3DInstanceSetTest, AFadingSetTakesTheFadePipelinesAndItsBordersInBothPasses) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        InstanceSet& set = f.AddSet({kLeft, kRight});
        set.fade = LodFade{.radius = 1.0f, .farScreenSize = 0.01f, .drawDistance = 50.0f};
        f.Render();

        const ShaderId shadow = ShaderIds::shadowDepth3DFadeInstanced;
        const ShaderId lit = ShaderIds::lit3DSurfaceShadowedFadeInstanced;
        EXPECT_EQ(f.DrawShaders(), (Vector<ShaderId>{shadow, shadow, lit, lit}));
        const LodFadeConstants wanted = MakeLodFadeConstants(f.scene.camera.position, MakeLodFadeBorders(*set.fade, std::tan(f.scene.camera.fovYRadians * 0.5f)));
        for (const RecordedDraw& draw : f.device->draws) {
            const auto written = draw.ConstantsAs<LodFadeConstants>(ConstantsSlot::Draw);
            EXPECT_EQ(std::memcmp(&written, &wanted, sizeof(wanted)), 0);
        }
        // Set once for the groups of the set, in each pass
        const auto isFadeBlock = [](const GpuCommand& command) { return command.kind == GpuCommandKind::SetConstants && command.constantsSlot == ConstantsSlot::Draw; };
        EXPECT_EQ(std::count_if(f.device->commands.begin(), f.device->commands.end(), isFadeBlock), 2);
        EXPECT_FLOAT_EQ(wanted.borders.w, 50.0f);
        EXPECT_GT(wanted.borders.y, 0.0f);

        const uint32_t buffers = f.device->buffersCreated;
        const uint32_t pipelines = f.device->pipelinesCreated;
        f.Render();
        EXPECT_EQ(f.device->buffersCreated, buffers);
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
        EXPECT_EQ(f.device->CountCommands(GpuCommandKind::AddFrameInstances), 0u);
    }

    TEST(Renderer3DInstanceSetTest, AFadingSetOfTwoSidesIsCulledByNeitherPass) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.AddSet({kLeft}, Material{.doubleSided = true}).fade = LodFade{.drawDistance = 50.0f};
        f.Render();

        ASSERT_EQ(f.DrawShaders(), (Vector<ShaderId>{ShaderIds::shadowDepth3DFadeInstanced, ShaderIds::lit3DSurfaceShadowedFadeInstanced}));
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().cullMode, CullMode::None);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().cullMode, CullMode::None);
    }

    TEST(Renderer3DInstanceSetTest, ASwayingSetThatFadesCastsWithTheDepthShaderOfTheFade) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        f.AddSet({kLeft}, Material{}, kSway).fade = LodFade{.drawDistance = 50.0f};
        f.scene.wind.strength = 1.0f;
        f.Render();

        ASSERT_EQ(f.DrawShaders(), (Vector<ShaderId>{ShaderIds::shadowDepth3DFadeInstanced, ShaderIds::lit3DSurfaceShadowedFadeInstanced}));
        const auto shadow = f.device->draws[0].ConstantsAs<ShadowPassWindConstants>(ConstantsSlot::Frame);
        const WindConstants wind = MakeWindConstants(f.scene.wind);
        EXPECT_EQ(std::memcmp(&shadow.wind, &wind.wind, sizeof(Vec4)), 0);
    }

    TEST(Renderer3DInstanceSetTest, TheFadeOfASetLeavesTheInstancesOfTheListAsTheyWere) {
        SetFixture f;
        f.scene.light.shadow = TestShadow();
        const Material leaves{.alphaCutoff = 0.5f};
        f.scene.instances.push_back(MeshInstance{f.cube.Get(), leaves, Mat4::Identity()});
        f.AddSet({kLeft}, leaves).fade = LodFade{.drawDistance = 50.0f};
        f.Render();

        // The set's draw of each pass comes before the list's
        ASSERT_EQ(f.DrawShaders(), (Vector<ShaderId>{ShaderIds::shadowDepth3DCutoutInstanced, ShaderIds::shadowDepth3DFadeInstanced, ShaderIds::lit3DSurfaceShadowedFadeInstanced,
                                                     ShaderIds::lit3DSurfaceShadowedInstanced}));
    }

    TEST(Renderer3DInstanceSetTest, TheCascadesAreFittedToTheGroupsThatCastAndEachDrawsThem) {
        SetFixture f;
        f.scene.light.shadow = DirectionalShadow{.resolution = kShadowResolution, .cascades = 2, .distance = 20.0f};
        // High toward the light over what the camera sees, and behind the camera: its shadow is in the picture, it is not
        const Vec3 tall = -f.scene.light.direction.Normalized() * 30.0f;
        f.AddSet({kLeft, tall});
        f.Render();

        // Both groups in each of two tiles, the one in view in the picture
        ASSERT_EQ(f.device->draws.size(), 5u);
        Vector<Optional<Aabb>> casters;
        for (const InstanceGroup& group : f.groups) {
            casters.push_back(group.bounds);
        }
        const ShadowCascades fit =
            FitShadowCascades(f.scene.camera, static_cast<float>(kOutputWidth) / static_cast<float>(kOutputHeight), f.scene.light.direction, *f.scene.light.shadow, {casters.data(), casters.size()});
        for (size_t tile = 0; tile < 2; ++tile) {
            const Mat4 drawn = f.device->draws[2 * tile].ConstantsAs<ShadowPassConstants>(ConstantsSlot::Frame).lightViewProjection;
            EXPECT_EQ(std::memcmp(drawn.Data(), fit.viewProjections[tile].Data(), sizeof(Mat4)), 0) << "tile " << tile;
        }
    }

}  // namespace BECore::Tests
