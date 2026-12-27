#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputSide = 64;
        constexpr uint32_t kBlockBytes = 32;
        constexpr size_t kSpeedOffset = 16;

        // The families: every member; the shader alone; one that reads the local lights; one whose Frame block is not the engine's; one whose
        // shadowed member declares the block with the cascades; one that declares it as it was before them; one that declares it as it was before
        // the wind
        constexpr StringView kWater = "R3dWater";
        constexpr StringView kPlain = "R3dPlain";
        constexpr StringView kOdd = "R3dOdd";
        constexpr StringView kLamps = "R3dLamps";
        constexpr StringView kLampsNoCamera = "R3dLampsNoCamera";
        constexpr StringView kLampsNoEnvironment = "R3dLampsNoEnvironment";
        constexpr StringView kLampsNoCascades = "R3dLampsNoCascades";
        constexpr StringView kCascaded = "R3dCascaded";
        constexpr StringView kNoWind = "R3dNoWind";

        /// The interface a surface shader declares, as its reflection would say it: a colour and a float in the material's block
        void AddShader(StringView name, bool shadowed, bool skinned, Vector<String> textures, uint32_t frameBytes = 0) {
            CompiledShader shader;
            shader.name = String(name);
            ShaderReflection& reflection = shader.reflection;
            reflection.frameConstantsSize = frameBytes != 0 ? frameBytes : static_cast<uint32_t>(shadowed ? sizeof(ShadowedFrameConstants) : sizeof(FrameConstants));
            reflection.drawConstantsSize = kBlockBytes;
            reflection.vertexLocations = {0, 1, 2, 3, 4, 5, 6, 7, 8};
            if (skinned) {
                reflection.vertexLocations.push_back(10);
                reflection.vertexLocations.push_back(11);
                reflection.storageStride = kJointStorageStride;
            }
            reflection.textureSlots = static_cast<uint32_t>(textures.size());
            reflection.textureNames = std::move(textures);
            reflection.parameters = {{.name = "color", .offset = 0, .components = 4, .color = true}, {.name = "speed", .offset = kSpeedOffset, .components = 1}};
            CoreManager::GetShaderLibrary().Add(std::move(shader));
        }

        void AddFamilies() {
            EngineEnvironment::EnsureCoreServices();
            AddShader(kWater, false, false, {"baseColor", "foam"});
            // Other slots than the unshadowed member's, so that only binding by name gets them right
            AddShader("R3dWaterShadowed", true, false, {"foam", "shadowMap", "baseColor"});
            AddShader("R3dWaterSkinned", false, true, {"baseColor", "foam"});
            AddShader(kPlain, false, false, {"baseColor"});
            AddShader(kOdd, false, false, {"baseColor"}, static_cast<uint32_t>(sizeof(ShadowedFrameConstants)));
            AddShader(kLamps, false, false, {"baseColor"}, static_cast<uint32_t>(sizeof(LitFrameConstants)));
            AddShader(kLampsNoCamera, false, false, {"baseColor"}, kLitFrameBytesWithoutCamera);
            AddShader(kLampsNoEnvironment, false, false, {"baseColor"}, kLitFrameBytesWithoutEnvironment);
            AddShader(kLampsNoCascades, false, false, {"baseColor"}, kLitFrameBytesWithoutCascades);
            AddShader(kCascaded, false, false, {"baseColor"});
            AddShader("R3dCascadedShadowed", true, false, {"baseColor", "shadowMap"}, static_cast<uint32_t>(sizeof(LitFrameConstants)));
            AddShader(kNoWind, false, false, {"baseColor"});
            AddShader("R3dNoWindShadowed", true, false, {"baseColor", "shadowMap"}, kLitFrameBytesWithoutWind);
        }

        IntrusivePtr<MaterialResource> MakeMaterial(StringView shader, float speed = 1.0f) {
            MaterialAsset asset;
            asset.shader = PoolString::Intern(shader);
            MaterialParameter parameter;
            parameter.name = "speed"_intern;
            parameter.x = speed;
            asset.parameters.push_back(parameter);
            return MaterialResource::Create("renderer3d.material.xml"_intern, std::move(asset));
        }

        /// A material of the lit surface in a state of its own
        IntrusivePtr<MaterialResource> MakeState(CullMode cull, BlendMode blend, bool depthWrite = true) {
            MaterialAsset asset;
            asset.cull = cull;
            asset.blend = blend;
            asset.depthWrite = depthWrite;
            return MaterialResource::Create("state.material.xml"_intern, std::move(asset));
        }

        float SpeedOf(const RecordedDraw& draw) {
            const Vector<std::byte>& block = draw.constants[static_cast<size_t>(ConstantsSlot::Draw)];
            float speed = 0.0f;
            if (block.size() >= kSpeedOffset + sizeof(speed)) {
                std::memcpy(&speed, block.data() + kSpeedOffset, sizeof(speed));
            }
            return speed;
        }

        StringView ShaderOf(const RecordedDraw& draw) {
            return draw.pipeline->GetDesc().shader.ToStringView();
        }

        struct MaterialFixture {
            MaterialFixture() : device(New<RecordingGpuDevice>()) {
                AddFamilies();
                renderer.width = static_cast<float>(kOutputSide);
                renderer.height = static_cast<float>(kOutputSide);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube());
                Vector<SkinnedVertex3D> vertices(3);
                const Array<uint32_t, 3> indices{0, 1, 2};
                skinned = Mesh::CreateSkinned(*device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
            }

            /// A surface that shows @p material, which the fixture holds as whoever fills instances does
            Material SurfaceOf(const IntrusivePtr<MaterialResource>& material) {
                materials.push_back(material);
                Material surface;
                material->Apply(surface);
                return surface;
            }

            void Add(const Material& material) {
                scene.instances.push_back(MeshInstance{cube.Get(), material, Mat4::Identity()});
            }

            void AddSkinned(const Material& material) {
                scene.instances.push_back(MeshInstance{skinned.Get(), material, Mat4::Identity(), {&pose, 1}});
            }

            void CastShadows() {
                scene.light.shadow = DirectionalShadow{};
            }

            void Render() {
                device->draws.clear();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << (device->errors.empty() ? "" : device->errors.front().c_str());
            }

            /// The draws of the lit pass, in order, without its sky
            [[nodiscard]] Vector<const RecordedDraw*> Lit() const {
                Vector<const RecordedDraw*> lit;
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().colorAttachment && draw.pipeline->GetDesc().shader != ShaderIds::sky) {
                        lit.push_back(&draw);
                    }
                }
                return lit;
            }

            Vector<IntrusivePtr<MaterialResource>> materials;
            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<Mesh> skinned;
            Mat4 pose = Mat4::Identity();
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DMaterialTest, AShaderOfTheMaterialIsDrawnWithItsStateBlockAndTexturesByName) {
        MaterialFixture f;
        MaterialAsset asset = MakeMaterial(kWater, 2.0f)->GetAsset();
        asset.cull = CullMode::None;
        asset.depthTest = false;
        const IntrusivePtr<MaterialResource> water = MaterialResource::Create("water.material.xml"_intern, asset);
        const IntrusivePtr<ITexture> foam = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        water->SetTexture("foam"_intern, foam);
        Material surface = f.SurfaceOf(water);
        surface.texture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        f.Add(surface);
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        const RecordedDraw& draw = *f.Lit()[0];
        const PipelineDesc& desc = draw.pipeline->GetDesc();
        EXPECT_EQ(desc.shader, "R3dWater"_intern);
        EXPECT_EQ(desc.cullMode, CullMode::None);
        EXPECT_FALSE(desc.depthTest);
        EXPECT_TRUE(desc.depthWrite);
        EXPECT_EQ(desc.drawConstantsSize, kBlockBytes);
        EXPECT_EQ(SpeedOf(draw), 2.0f);
        EXPECT_EQ(draw.textures[0], surface.texture.Get());
        EXPECT_EQ(draw.textures[1], foam.Get());
    }

    TEST(Renderer3DMaterialTest, UnderATonemapTheMaterialsPipelinesAreMadeForTheFloatTargetAndKeptWhenItIsSwitchedOff) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kWater)));
        f.Add(f.SurfaceOf(MakeState(CullMode::Front, BlendMode::Add)));
        f.scene.post = PostSettings{Tonemap::Aces, 1.0f};
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 3u);  // the two lit draws and the tonemap
        for (size_t i = 0; i < 2; ++i) {
            EXPECT_EQ(f.device->draws[i].pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float) << f.device->draws[i].pipeline->GetDesc().shader.CStr();
        }
        EXPECT_EQ(f.device->draws[2].pipeline->GetDesc().shader, ShaderIds::tonemapAces);

        f.scene.post = PostSettings{};
        f.Render();
        ASSERT_EQ(f.device->draws.size(), 2u);
        for (const RecordedDraw& draw : f.device->draws) {
            EXPECT_EQ(draw.pipeline->GetDesc().colorFormat, ColorFormat::Output) << draw.pipeline->GetDesc().shader.CStr();
        }

        const uint32_t made = f.device->pipelinesCreated;
        f.scene.post = PostSettings{Tonemap::Aces, 1.0f};
        f.Render();
        EXPECT_EQ(f.device->pipelinesCreated, made);
    }

    TEST(Renderer3DMaterialTest, AMemberIsGivenTheFrameBlockItDeclaresWithTheLocalLightsOrWithout) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kPlain)));
        f.Add(f.SurfaceOf(MakeMaterial(kLamps)));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kPlain);
        EXPECT_EQ(f.Lit()[0]->constants[0].size(), sizeof(FrameConstants));
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), kLamps);
        EXPECT_EQ(f.Lit()[1]->constants[0].size(), sizeof(LitFrameConstants));
    }

    TEST(Renderer3DMaterialTest, AShaderThatDeclaresTheBlockAsItWasBeforeTheCameraStillDrawsWithTheLocalLights) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kLampsNoCamera)));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kLampsNoCamera);
        EXPECT_EQ(f.Lit()[0]->constants[0].size(), kLitFrameBytesWithoutCamera);
    }

    TEST(Renderer3DMaterialTest, AShaderThatDeclaresTheBlockAsItWasBeforeTheEnvironmentStillDrawsWithTheCamera) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kLampsNoEnvironment)));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kLampsNoEnvironment);
        EXPECT_EQ(f.Lit()[0]->constants[0].size(), kLitFrameBytesWithoutEnvironment);
    }

    TEST(Renderer3DMaterialTest, AShaderThatDeclaresTheBlockAsItWasBeforeTheCascadesStillDrawsWithTheFog) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kLampsNoCascades)));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kLampsNoCascades);
        EXPECT_EQ(f.Lit()[0]->constants[0].size(), kLitFrameBytesWithoutCascades);
    }

    TEST(Renderer3DMaterialTest, AShaderThatDeclaresTheBlockAsItWasBeforeTheWindStillDrawsAndReadsTheCascades) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kNoWind)));
        f.CastShadows();
        f.scene.light.shadow->cascades = 2;
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "R3dNoWindShadowed");
        EXPECT_EQ(f.Lit()[0]->constants[0].size(), kLitFrameBytesWithoutWind);
    }

    TEST(Renderer3DMaterialTest, ASetOfAMaterialsOwnShaderCastsUnbentInTheWind) {
        MaterialFixture f;
        const Material water = f.SurfaceOf(MakeMaterial(kWater));
        InstanceData data = InstanceBatches::MakeData(MeshInstance{f.cube.Get(), water, Mat4::Identity()});
        InstanceBatches::Bend(data, 0.5f, Vec3{}, 0.0f);
        const IntrusivePtr<IGpuBuffer> buffer = f.device->CreateBuffer({BufferUsage::Vertex, sizeof(data), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
        const InstanceGroup group{.bounds = Aabb{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{0.5f, 0.5f, 0.5f}}, .count = 1, .sway = 0.5f};
        f.scene.instanceSets.push_back(InstanceSet{f.cube.Get(), water, buffer.Get(), {&group, 1}, 1.0f, 100.0f});
        f.CastShadows();
        f.scene.wind.strength = 1.0f;
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::shadowDepth3DInstanced);
        EXPECT_EQ(ShaderOf(f.device->draws[1]), "R3dWaterShadowed");
    }

    TEST(Renderer3DMaterialTest, ASetOfAMaterialsOwnShaderIsDrawnWholeWhateverItsFadeSays) {
        MaterialFixture f;
        const Material water = f.SurfaceOf(MakeMaterial(kWater));
        const InstanceData data = InstanceBatches::MakeData(MeshInstance{f.cube.Get(), water, Mat4::Identity()});
        const IntrusivePtr<IGpuBuffer> buffer = f.device->CreateBuffer({BufferUsage::Vertex, sizeof(data), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
        const InstanceGroup group{.bounds = Aabb{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{0.5f, 0.5f, 0.5f}}, .count = 1};
        InstanceSet set{f.cube.Get(), water, buffer.Get(), {&group, 1}};
        // A draw distance that ends before the group
        set.fade = LodFade{.drawDistance = 0.5f};
        f.scene.instanceSets.push_back(std::move(set));
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 1u);
        EXPECT_EQ(ShaderOf(f.device->draws[0]), kWater);
    }

    TEST(Renderer3DMaterialTest, AFadingInstanceOfAMaterialsOwnStateKeepsBothTheStateAndTheFade) {
        MaterialFixture f;
        const Material glow = f.SurfaceOf(MakeState(CullMode::Back, BlendMode::Add));
        f.Add(glow);
        f.scene.instances.back().fade = 0.5f;
        f.Add(glow);
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DSurfaceFadeInstanced);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().blend, BlendMode::Add);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().blend, BlendMode::Add);
    }

    TEST(Renderer3DMaterialTest, AMaterialWithAShaderOfItsOwnDrawsTheSideWithTheLargerShareAlone) {
        MaterialFixture f;
        f.CastShadows();
        const Material water = f.SurfaceOf(MakeMaterial(kWater));
        for (const float fade : {0.3f, -0.3f}) {
            f.Add(water);
            f.scene.instances.back().fade = fade;
        }
        f.Render();

        // The outgoing one, whole, in the shadow map and in the picture
        ASSERT_EQ(f.device->draws.size(), 2u);
        for (const RecordedDraw& draw : f.device->draws) {
            EXPECT_EQ(draw.instanceCount, 1u);
            EXPECT_FLOAT_EQ(draw.InstanceAs<InstanceData>(0).pbr.w, 0.0f);
        }
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "R3dWaterShadowed");
    }

    TEST(Renderer3DMaterialTest, AFadingSetOfAMaterialsOwnStateKeepsBothTheStateAndTheFade) {
        MaterialFixture f;
        const Material glow = f.SurfaceOf(MakeState(CullMode::Back, BlendMode::Add));
        f.Add(glow);
        const InstanceData data = InstanceBatches::MakeData(MeshInstance{f.cube.Get(), glow, Mat4::Identity()});
        const IntrusivePtr<IGpuBuffer> buffer = f.device->CreateBuffer({BufferUsage::Vertex, sizeof(data), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
        const InstanceGroup group{.bounds = Aabb{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{0.5f, 0.5f, 0.5f}}, .count = 1};
        InstanceSet set{f.cube.Get(), glow, buffer.Get(), {&group, 1}};
        set.fade = LodFade{.drawDistance = 50.0f};
        f.scene.instanceSets.push_back(std::move(set));
        f.Render();

        // The set, then the instance of the list, which is not faded
        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DSurfaceFadeInstanced);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().blend, BlendMode::Add);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().blend, BlendMode::Add);
    }

    TEST(Renderer3DMaterialTest, AShadowedMemberWithoutTheCascadesGivesWayToTheUnshadowedOneWhileTheLightHasThem) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kWater)));
        f.Add(f.SurfaceOf(MakeMaterial(kCascaded)));
        f.CastShadows();
        f.scene.light.shadow->cascades = 2;
        LogRecorder log;
        f.Render();
        f.Render();
        LogEvent::Flush();

        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kWater);
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), "R3dCascadedShadowed");
        EXPECT_TRUE(f.Lit()[1]->depthTextures[1] != nullptr);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"R3dWaterShadowed"}), 1u);

        // The fixed box is one map again, which the member reads
        f.scene.light.shadow->cascades = 0;
        f.Render();
        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "R3dWaterShadowed");
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), "R3dCascadedShadowed");

        f.scene.light.shadow->cascades = 2;
        f.Render();
        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kWater);
    }

    TEST(Renderer3DMaterialTest, AShadowedSceneTakesTheShadowedMemberAndGivesItTheShadowMapByName) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kWater)));
        f.CastShadows();
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        const RecordedDraw& draw = *f.Lit()[0];
        EXPECT_EQ(ShaderOf(draw), "R3dWaterShadowed");
        EXPECT_EQ(draw.constants[0].size(), sizeof(ShadowedFrameConstants));
        ASSERT_TRUE(draw.depthTextures[1] != nullptr);
        // Nothing names a picture, so the others are white
        ASSERT_TRUE(draw.textures[0] != nullptr);
        EXPECT_EQ(draw.textures[0], draw.textures[2]);
    }

    TEST(Renderer3DMaterialTest, WithoutAShadowedMemberTheShaderReadsTheUnshadowedFrameAndTheNextSurfaceItsShadowMapAgain) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kPlain)));
        f.Add(Material{});
        f.CastShadows();
        f.Render();

        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), kPlain);
        EXPECT_EQ(f.Lit()[0]->constants[0].size(), sizeof(FrameConstants));
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), "Lit3DShadowedInstanced");
        EXPECT_TRUE(f.Lit()[1]->depthTextures[1] != nullptr);
    }

    TEST(Renderer3DMaterialTest, TheSurfaceAfterAShaderOfAMaterialHasItsEnvironmentAndItsShadowMapBound) {
        MaterialFixture f;
        const Vector<uint16_t> texels(2 * kHdrImageComponents, 0);
        Environment3D environment;
        environment.specular = f.renderer.CreateHdrTexture({2, 1, 1, texels});
        ASSERT_TRUE(environment.specular);
        f.scene.environment = environment;
        f.Add(f.SurfaceOf(MakeMaterial(kPlain)));
        f.Add(Material{});
        f.CastShadows();
        f.Render();

        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), "Lit3DShadowedInstanced");
        EXPECT_TRUE(f.Lit()[1]->depthTextures[1] != nullptr);
        EXPECT_EQ(f.Lit()[1]->textures[2], environment.specular.Get());
    }

    TEST(Renderer3DMaterialTest, ASkinnedMeshTakesTheSkinnedMemberElseTheEnginesSkinnedShader) {
        MaterialFixture f;
        f.AddSkinned(f.SurfaceOf(MakeMaterial(kWater)));
        f.AddSkinned(f.SurfaceOf(MakeMaterial(kPlain)));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "R3dWaterSkinned");
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), "Lit3DSkinned");

        // No SkinnedShadowed: the skinned one serves a shadowed scene, unshadowed
        f.CastShadows();
        f.Render();
        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "R3dWaterSkinned");
        EXPECT_EQ(ShaderOf(*f.Lit()[1]), "Lit3DSkinnedShadowed");
    }

    TEST(Renderer3DMaterialTest, AShaderThatFitsNoSurfaceIsSaidOnceAndDrawnAsTheLitSurface) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeMaterial(kOdd)));
        LogRecorder log;
        f.Render();
        f.Render();
        LogEvent::Flush();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "Lit3DInstanced");
        EXPECT_TRUE(f.Lit()[0]->constants[1].empty());
        EXPECT_EQ(log.Count(LogLevel::Error, {"R3dOdd"}), 1u);
    }

    TEST(Renderer3DMaterialTest, TheLitSurfaceInAStateOfItsOwnAndABlendedOneAfterTheOpaque) {
        MaterialFixture f;
        const IntrusivePtr<MaterialResource> glow = MakeState(CullMode::Back, BlendMode::Add, false);
        const IntrusivePtr<MaterialResource> inside = MakeState(CullMode::Front, BlendMode::Alpha);
        f.Add(f.SurfaceOf(glow));
        f.Add(f.SurfaceOf(inside));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 2u);
        const PipelineDesc& front = f.Lit()[0]->pipeline->GetDesc();
        EXPECT_EQ(front.cullMode, CullMode::Front);
        EXPECT_EQ(front.blend, BlendMode::Alpha);
        const PipelineDesc& added = f.Lit()[1]->pipeline->GetDesc();
        EXPECT_EQ(added.shader, "Lit3DInstanced"_intern);
        EXPECT_EQ(added.blend, BlendMode::Add);
        EXPECT_FALSE(added.depthWrite);
    }

    TEST(Renderer3DMaterialTest, CullNoneCastsFromBothSides) {
        MaterialFixture f;
        f.Add(f.SurfaceOf(MakeState(CullMode::None, BlendMode::Alpha)));
        f.CastShadows();
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().cullMode, CullMode::None);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().cullMode, CullMode::None);
    }

    TEST(Renderer3DMaterialTest, CullFrontDropsTheFrontFacesInEveryPassThatDrawsTheMesh) {
        MaterialFixture f;
        const IntrusivePtr<MaterialResource> inside = MakeState(CullMode::Front, BlendMode::Alpha);
        f.Add(f.SurfaceOf(inside));
        Material seeThrough = f.SurfaceOf(inside);
        seeThrough.tint.a = 128;
        f.Add(seeThrough);
        f.scene.instances[0].motionId = 1;
        f.scene.instances[1].motionId = 2;
        f.CastShadows();
        f.scene.ambientOcclusion.strength = 1.0f;
        f.scene.post.tonemap = Tonemap::Aces;
        f.scene.post.view = PostView::Motion;
        f.Render();
        for (MeshInstance& instance : f.scene.instances) {
            instance.model = Mat4::Translation(Vec3{0.5f, 0.0f, 0.0f});
        }
        f.Render();

        size_t depthOnly = 0;
        size_t moved = 0;
        size_t reactive = 0;
        for (const RecordedDraw& draw : f.device->draws) {
            const PipelineDesc& desc = draw.pipeline->GetDesc();
            if (!desc.colorAttachment) {
                ++depthOnly;
            } else if (desc.shader == PoolString(ShaderIds::objectMotion)) {
                ++moved;
            } else if (desc.shader == PoolString(ShaderIds::motionReactive)) {
                ++reactive;
            } else {
                continue;  // the lit pass and the full-screen triangles
            }
            EXPECT_EQ(desc.cullMode, CullMode::Front) << desc.shader.CStr();
        }
        EXPECT_EQ(depthOnly, 2u) << "the shadow map and the occluders";
        EXPECT_EQ(moved, 1u);
        EXPECT_EQ(reactive, 1u);
    }

    TEST(Renderer3DMaterialTest, ACutoutCastsCutOutUnlessItsMaterialHasAShaderOfItsOwn) {
        MaterialFixture f;
        Material shaded = f.SurfaceOf(MakeMaterial(kWater));
        shaded.alphaCutoff = 0.5f;
        Material inState = f.SurfaceOf(MakeState(CullMode::None, BlendMode::Alpha));
        inState.alphaCutoff = 0.5f;
        f.Add(shaded);
        f.Add(inState);
        f.CastShadows();
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 4u);
        EXPECT_EQ(ShaderOf(f.device->draws[0]), "ShadowDepth3DInstanced");
        EXPECT_EQ(ShaderOf(f.device->draws[1]), "ShadowDepth3DCutoutInstanced");
    }

    TEST(Renderer3DMaterialTest, AChangedValueIsInTheBlockOfTheNextFrameWithNoNewPipeline) {
        MaterialFixture f;
        const IntrusivePtr<MaterialResource> slow = MakeMaterial(kWater, 1.0f);
        const IntrusivePtr<MaterialResource> fast = MakeMaterial(kWater, 4.0f);
        f.Add(f.SurfaceOf(slow));
        f.Add(f.SurfaceOf(fast));
        f.Render();
        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(SpeedOf(*f.Lit()[0]), 1.0f);
        EXPECT_EQ(SpeedOf(*f.Lit()[1]), 4.0f);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);

        ASSERT_TRUE(slow->SetParameter("speed"_intern, {3.0f}));
        f.Render();
        EXPECT_EQ(SpeedOf(*f.Lit()[0]), 3.0f);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
    }

    TEST(Renderer3DMaterialTest, AReloadedValueDrawsNewBytesAndNoNewPipelineAndItsFrameAllocatesNothing) {
        MaterialFixture f;
        const IntrusivePtr<MaterialResource> water = MakeMaterial(kWater, 1.0f);
        f.Add(f.SurfaceOf(water));
        f.Render();

        MaterialAsset asset = water->GetAsset();
        asset.parameters[0].x = 6.0f;
        water->Reload(asset);
        f.Render();
        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(SpeedOf(*f.Lit()[0]), 6.0f);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);

        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        const PassDesc base;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());
        asset.parameters[0].x = 8.0f;
        water->Reload(asset);
        ExpectNoAllocations([&] { EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value()); });
    }

    TEST(Renderer3DMaterialTest, AWarmFrameOfMaterialsAllocatesNothing) {
        MaterialFixture f;
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        const IntrusivePtr<MaterialResource> water = MakeMaterial(kWater);
        f.Add(f.SurfaceOf(water));
        f.Add(f.SurfaceOf(MakeMaterial(kOdd)));
        f.Add(f.SurfaceOf(MakeState(CullMode::Front, BlendMode::Add)));
        f.AddSkinned(f.SurfaceOf(water));
        f.CastShadows();
        // The environment, its sky (on by default) and the fog are part of a warm frame
        const Vector<uint16_t> texels(2 * kHdrImageComponents, 0);
        Environment3D environment;
        environment.specular = f.renderer.CreateHdrTexture({2, 1, 1, texels});
        f.scene.environment = environment;
        f.scene.fog.density = 0.1f;
        const PassDesc base;
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        const PoolString speed = "speed"_intern;
        ExpectNoAllocations([&] {
            EXPECT_TRUE(water->SetParameter(speed, {7.0f}));
            EXPECT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());
        });
    }

    TEST(Renderer3DMaterialTest, ARefusedStateIsAskedForOnceAndDrawnByTheEnginesPipeline) {
        MaterialFixture f;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.blend == BlendMode::Add; };
        f.Add(f.SurfaceOf(MakeState(CullMode::Back, BlendMode::Add)));
        LogRecorder log;
        f.Render();
        f.Render();
        LogEvent::Flush();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(ShaderOf(*f.Lit()[0]), "Lit3DInstanced");
        EXPECT_EQ(f.Lit()[0]->pipeline->GetDesc().blend, BlendMode::Alpha);
        EXPECT_EQ(f.device->pipelinesRefused, 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"refused by the test"}), 1u);
    }

    TEST(Renderer3DMaterialTest, ANormalMapLeftOffTheSurfaceIsNotBoundFromTheMaterial) {
        MaterialFixture f;
        AddShader("R3dBumpy", false, false, {"baseColor", "normalMap"});
        const IntrusivePtr<MaterialResource> bumpy = MakeMaterial("R3dBumpy");
        const IntrusivePtr<ITexture> bumps = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        bumpy->SetTexture("normalMap"_intern, bumps);
        // The colour is a part of its texture, the material's normal map the whole of its own
        Material surface;
        surface.texture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        surface.uvRect = {0.0f, 0.0f, 0.5f, 0.5f};
        bumpy->Apply(surface);
        f.materials.push_back(bumpy);
        f.Add(surface);
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_NE(f.Lit()[0]->textures[1], bumps.Get());
    }

    TEST(Renderer3DMaterialTest, AShaderOfItsOwnGetsTheMapsByTheirNamesAndOneThatAsksForNoneStillDraws) {
        MaterialFixture f;
        AddShader("R3dMapped", false, false, {"emissiveMap", "baseColor", "occlusionMap", "metallicRoughnessMap"});
        const IntrusivePtr<MaterialResource> mapped = MakeMaterial("R3dMapped");
        const IntrusivePtr<ITexture> emissive = New<RecordedTexture>(Vector<uint8_t>(4, 1), 1u, 1u);
        const IntrusivePtr<ITexture> occlusion = New<RecordedTexture>(Vector<uint8_t>(4, 2), 1u, 1u);
        const IntrusivePtr<ITexture> metallicRoughness = New<RecordedTexture>(Vector<uint8_t>(4, 3), 1u, 1u);
        Material surface = f.SurfaceOf(mapped);
        surface.emissiveMap = emissive;
        surface.occlusionMap = occlusion;
        surface.metallicRoughnessMap = metallicRoughness;
        f.Add(surface);
        // A shader that declares only the colour is drawn, whatever maps the instance has
        const IntrusivePtr<MaterialResource> plain = MakeMaterial(kPlain);
        Material other = f.SurfaceOf(plain);
        other.occlusionMap = occlusion;
        f.Add(other);
        f.Render();

        ASSERT_EQ(f.Lit().size(), 2u);
        EXPECT_EQ(f.Lit()[0]->textures[0], emissive.Get());
        EXPECT_EQ(f.Lit()[0]->textures[2], occlusion.Get());
        EXPECT_EQ(f.Lit()[0]->textures[3], metallicRoughness.Get());
        EXPECT_NE(f.Lit()[1]->textures[0], nullptr);
    }

    TEST(Renderer3DMaterialTest, EachSurfaceMapIsBoundWithItsWrapInBothPassesAndTheWhiteFillWithTheDefault) {
        MaterialFixture f;
        f.CastShadows();
        const IntrusivePtr<ITexture> picture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        Material surface;
        surface.texture = picture;
        surface.normalMap = picture;
        surface.occlusionMap = picture;
        surface.alphaCutoff = 0.5f;
        surface.wraps.baseColor = {TextureWrap::Repeat, TextureWrap::Clamp};
        surface.wraps.normal = {TextureWrap::Mirror, TextureWrap::Mirror};
        surface.wraps.occlusion = {TextureWrap::Clamp, TextureWrap::Repeat};
        // No emissive map, so this wrap reaches no binding
        surface.wraps.emissive = {TextureWrap::Repeat, TextureWrap::Repeat};
        f.Add(surface);
        f.Render();

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].samplings[0].wrap, surface.wraps.baseColor) << "the cut-out shadow";
        ASSERT_EQ(f.Lit().size(), 1u);
        const Array<TextureSampling, kMaxTextureSlots>& samplings = f.Lit()[0]->samplings;
        EXPECT_EQ(samplings[0].wrap, surface.wraps.baseColor);
        EXPECT_EQ(samplings[2].wrap, surface.wraps.normal);
        EXPECT_EQ(samplings[3].wrap, TextureWrapping{});
        EXPECT_EQ(samplings[4].wrap, surface.wraps.occlusion);
        EXPECT_EQ(samplings[5].wrap, TextureWrapping{});
        EXPECT_EQ(samplings[6].wrap, (TextureWrapping{TextureWrap::Repeat, TextureWrap::Clamp})) << "the environment";
    }

    TEST(Renderer3DMaterialTest, AShaderOfItsOwnReadsASurfaceMapAsTheInstanceSaysAndItsOtherTexturesAsTheMaterialDoes) {
        MaterialFixture f;
        AddShader("R3dWrapped", false, false, {"emissiveMap", "baseColor", "foam"});
        const IntrusivePtr<MaterialResource> wrapped = MakeMaterial("R3dWrapped");
        const IntrusivePtr<ITexture> picture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        const TextureWrapping ofFoam{TextureWrap::Mirror, TextureWrap::Repeat};
        wrapped->SetTexture("foam"_intern, picture, ofFoam);
        Material surface = f.SurfaceOf(wrapped);
        surface.texture = picture;
        surface.emissiveMap = picture;
        surface.wraps.baseColor = {TextureWrap::Repeat, TextureWrap::Repeat};
        surface.wraps.emissive = {TextureWrap::Clamp, TextureWrap::Mirror};
        f.Add(surface);
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(f.Lit()[0]->samplings[0].wrap, surface.wraps.emissive);
        EXPECT_EQ(f.Lit()[0]->samplings[1].wrap, surface.wraps.baseColor);
        EXPECT_EQ(f.Lit()[0]->samplings[2].wrap, ofFoam);
    }

    TEST(Renderer3DMaterialTest, AShaderOfItsOwnReadsTheEnvironmentRepeatingInU) {
        MaterialFixture f;
        AddShader("R3dSkylit", false, false, {"baseColor", "environmentMap"});
        f.Add(f.SurfaceOf(MakeMaterial("R3dSkylit")));
        f.Render();

        ASSERT_EQ(f.Lit().size(), 1u);
        EXPECT_EQ(f.Lit()[0]->samplings[1].wrap, (TextureWrapping{TextureWrap::Repeat, TextureWrap::Clamp}));
    }

    TEST(Renderer3DMaterialTest, TheTexturesOfMeshesAreReadAtTheScenesAnisotropyAsFarAsTheDeviceCan) {
        MaterialFixture f;
        f.CastShadows();
        const IntrusivePtr<ITexture> picture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        Material cutOut;
        cutOut.texture = picture;
        cutOut.alphaCutoff = 0.5f;
        f.Add(cutOut);
        const IntrusivePtr<MaterialResource> plain = MakeMaterial(kPlain);
        Material own = f.SurfaceOf(plain);
        own.texture = picture;
        f.Add(own);
        f.scene.anisotropy = 8;
        f.Render();

        // The surface shaders and the material's own shader alike
        ASSERT_EQ(f.Lit().size(), 2u);
        for (const RecordedDraw* draw : f.Lit()) {
            EXPECT_EQ(draw->samplings[0].anisotropy, 8u);
        }
        for (const RecordedDraw& draw : f.device->draws) {
            if (!draw.pipeline->GetDesc().colorAttachment) {
                EXPECT_EQ(draw.samplings[0].anisotropy, 1u) << "the shadow map";
            } else {
                // The white fill and the environment behind the colour
                EXPECT_EQ(draw.samplings[6].anisotropy, 1u);
            }
        }

        f.device->maxAnisotropy = 4;
        f.Render();
        for (const RecordedDraw* draw : f.Lit()) {
            EXPECT_EQ(draw->samplings[0].anisotropy, 4u);
        }
    }

    TEST(InstanceBatchesMaterialTest, AMaterialWithItsOwnPipelineIsADrawOfItsOwnAndTheShadowPassTakesNoNotice) {
        MaterialFixture f;
        const IntrusivePtr<MaterialResource> water = MakeMaterial(kWater);
        const IntrusivePtr<MaterialResource> ordinary = MakeState(CullMode::Back, BlendMode::Alpha);
        f.Add(Material{});
        f.Add(f.SurfaceOf(water));
        f.Add(f.SurfaceOf(ordinary));
        f.Add(f.SurfaceOf(water));

        InstanceBatches batches;
        batches.Build({f.scene.instances.data(), f.scene.instances.size()});

        // A material in the surface's own state joins the plain ones
        ASSERT_EQ(batches.LitDraws().size(), 2u);
        EXPECT_EQ(batches.LitDraws()[0].material, nullptr);
        EXPECT_EQ(batches.LitDraws()[0].instanceCount, 2u);
        EXPECT_EQ(batches.LitDraws()[1].material, water.Get());
        EXPECT_EQ(batches.LitDraws()[1].instanceCount, 2u);
        ASSERT_EQ(batches.ShadowDraws().size(), 1u);
        EXPECT_EQ(batches.ShadowDraws()[0].instanceCount, 4u);
    }

    TEST(InstanceBatchesMaterialTest, AMaterialThatKeepsTheListOrderIsDrawnAfterTheOpaqueInThatOrder) {
        MaterialFixture f;
        const IntrusivePtr<MaterialResource> glow = MakeState(CullMode::Back, BlendMode::Add);
        const IntrusivePtr<MaterialResource> glass = MakeState(CullMode::Back, BlendMode::Alpha, false);
        f.Add(f.SurfaceOf(glow));
        f.Add(f.SurfaceOf(glass));
        f.Add(f.SurfaceOf(glow));
        f.Add(Material{});

        InstanceBatches batches;
        batches.Build({f.scene.instances.data(), f.scene.instances.size()});

        ASSERT_EQ(batches.LitDraws().size(), 4u);
        EXPECT_EQ(batches.LitDraws()[0].material, nullptr);
        EXPECT_EQ(batches.LitDraws()[1].material, glow.Get());
        EXPECT_EQ(batches.LitDraws()[2].material, glass.Get());
        EXPECT_EQ(batches.LitDraws()[3].material, glow.Get());
    }

}  // namespace BECore::Tests
