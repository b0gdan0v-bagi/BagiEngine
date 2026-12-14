#include <BECore/AssetViewTargets.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/AssetInspector/MaterialPreview.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_material_preview";
        constexpr const char* kSample = "test_material_preview/sample_rig.glb";
        /// Paths no file has: a case puts resources of its own into the cache under them
        constexpr const char* kMadeModel = "test_material_preview/made.glb";
        constexpr const char* kMaterial = "test_material_preview/shown.material.xml";
        constexpr StringView kShader = "MaterialPreviewSurface";
        constexpr const char* kSpriteMaterial = "test_material_preview/flat.material.xml";
        constexpr const char* kSpriteShader = "MaterialPreviewSprite";
        constexpr const char* kPicked = "test_material_preview/picked.png";
        constexpr uint32_t kBlockBytes = 32;
        constexpr uint32_t kWiderBlockBytes = 48;
        constexpr size_t kCubeIndices = 36;
        constexpr size_t kQuadIndices = 6;

        /// A surface shader for static meshes alone, so a skinned mesh takes the engine's
        CompiledShader MakeSurfaceShader(uint32_t blockBytes) {
            CompiledShader shader;
            shader.name = String(kShader);
            shader.reflection.frameConstantsSize = static_cast<uint32_t>(sizeof(FrameConstants));
            shader.reflection.drawConstantsSize = blockBytes;
            shader.reflection.vertexLocations = {0, 1, 2, 3, 4, 5, 6, 7, 8};
            shader.reflection.textureSlots = 1;
            shader.reflection.textureNames = {"baseColor"};
            shader.reflection.parameters = {{.name = "speed", .offset = 0, .components = 1}};
            return shader;
        }

        MaterialAsset SurfaceAsset() {
            MaterialAsset asset;
            asset.shader = PoolString::Intern(kShader);
            MaterialParameter& speed = asset.parameters.emplace_back();
            speed.name = "speed"_intern;
            speed.x = 1.0f;
            return asset;
        }

        /// The triangles of @p draw that the camera sees from their front: counter-clockwise in clip space
        size_t FrontTriangles(const RecordedDraw& draw) {
            const Vector<std::byte>& vertexBytes = static_cast<const RecordedGpuBuffer*>(draw.vertexBuffer)->GetBytes();
            const Vector<std::byte>& indexBytes = static_cast<const RecordedGpuBuffer*>(draw.indexBuffer)->GetBytes();
            const Mat4 transform = draw.ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection * draw.InstanceAs<InstanceData>(0).model;
            const auto corner = [&](uint32_t at) {
                uint32_t index = 0;
                if (draw.indexType == IndexType::Uint16) {
                    uint16_t narrow = 0;
                    std::memcpy(&narrow, indexBytes.data() + at * sizeof(narrow), sizeof(narrow));
                    index = narrow;
                } else {
                    std::memcpy(&index, indexBytes.data() + at * sizeof(index), sizeof(index));
                }
                Vertex3D vertex;
                std::memcpy(&vertex, vertexBytes.data() + index * sizeof(vertex), sizeof(vertex));
                const Vec4 clip = transform * Vec4{vertex.position.x, vertex.position.y, vertex.position.z, 1.0f};
                return Vec2{clip.x / clip.w, clip.y / clip.w};
            };
            size_t front = 0;
            for (uint32_t i = 0; i < draw.indexCount; i += 3) {
                const Vec2 a = corner(i);
                const Vec2 b = corner(i + 1);
                const Vec2 c = corner(i + 2);
                front += (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) > 0.0f ? 1 : 0;
            }
            return front;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    /// The folder of the sample model is mounted; the current renderer has a GPU device, render targets and a PNG decoder
    class MaterialPreviewTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
            CoreManager::GetShaderLibrary().Add(MakeSurfaceShader(kBlockBytes));
            CoreManager::GetShaderLibrary().Add(MakeCookedSprite(kSpriteShader, kBlockBytes / 2));
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMount), AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData")));
            _device = New<RecordingGpuDevice>();
            _renderer = MakeRenderer(_device);
            _material = MaterialResource::Create(PoolString::Intern(kMaterial), SurfaceAsset());
            Put(kMaterial, _material);
        }

        void TearDown() override {
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMount));
        }

        /// The new renderer is the current one
        IntrusivePtr<TargetRenderer> MakeRenderer(IntrusivePtr<IGpuDevice> device) {
            IntrusivePtr<TargetRenderer> renderer = New<TargetRenderer>(_targets);
            renderer->SetGpuDevice(std::move(device));
            renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(renderer);
            return renderer;
        }

        /// What a load of @p path answers from now on
        static void Put(StringView path, IntrusivePtr<IResource> resource) {
            // The manager has no way to hand it a resource, and the object behind the const view is not const
            const_cast<ResourceCache&>(CoreManager::GetResourceManager().GetCache()).Put(PoolString::Intern(path), std::move(resource));
        }

        /// A material of the sprite shader under `kSpriteMaterial`
        static IntrusivePtr<MaterialResource> PutSpriteMaterial() {
            MaterialAsset asset;
            asset.shader = PoolString::Intern(StringView(kSpriteShader));
            IntrusivePtr<MaterialResource> material = MaterialResource::Create(PoolString::Intern(kSpriteMaterial), std::move(asset));
            Put(kSpriteMaterial, material);
            return material;
        }

        /// The one draw of one more render of @p preview, which must give a picture; an empty one when it was not one draw
        DrawCall DrawPicture(MaterialPreview& preview) {
            _renderer->ClearCalls();
            EXPECT_NE(preview.Render(*_renderer, {}), nullptr) << String(preview.GetProblem()).c_str();
            EXPECT_EQ(_renderer->calls.size(), 1u);
            return _renderer->calls.size() == 1 ? _renderer->calls.front() : DrawCall{};
        }

        /// The draws of one more frame of @p preview, which must give a picture
        const Vector<RecordedDraw>& Draw(MaterialPreview& preview, const Lights3D& lights = {}) {
            _device->NewFrame();
            _device->commands.clear();
            _device->draws.clear();
            EXPECT_NE(preview.Render(*_renderer, lights), nullptr) << String(preview.GetProblem()).c_str();
            EXPECT_TRUE(_device->errors.empty()) << (_device->errors.empty() ? "" : _device->errors.front().c_str());
            return _device->draws;
        }

        TargetTally _targets;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<TargetRenderer> _renderer;
        IntrusivePtr<MaterialResource> _material;
    };

    TEST_F(MaterialPreviewTest, AShapeIsDrawnWithTheMaterialInOneClearedPassIntoTheTarget) {
        MaterialPreview preview(PoolString::Intern(kMaterial));

        const IRenderTarget* const target = preview.Render(*_renderer, {});
        ASSERT_NE(target, nullptr) << String(preview.GetProblem()).c_str();
        EXPECT_TRUE(preview.GetProblem().empty());
        const Vector<const GpuCommand*> passes = _device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 1u);
        EXPECT_EQ(passes[0]->pass.target, target);
        EXPECT_EQ(passes[0]->pass.colorLoadOp, PassLoadOp::Clear);
        ASSERT_EQ(_device->draws.size(), 1u);
        EXPECT_EQ(_device->draws[0].pipeline->GetDesc().shader.ToStringView(), kShader);
    }

    TEST_F(MaterialPreviewTest, EachShapeDrawsItsOwnMeshSeenAsItOpens) {
        MaterialPreview preview(PoolString::Intern(kMaterial));
        ASSERT_EQ(Draw(preview).size(), 1u);
        const size_t sphere = _device->draws[0].indexCount;
        EXPECT_GT(sphere, kCubeIndices);

        preview.SetShape(MaterialPreviewShape::Cube);
        ASSERT_EQ(Draw(preview).size(), 1u);
        EXPECT_EQ(_device->draws[0].indexCount, kCubeIndices);
        EXPECT_EQ(FrontTriangles(_device->draws[0]), 6u) << "three sides of two triangles";

        preview.SetShape(MaterialPreviewShape::Quad);
        ASSERT_EQ(Draw(preview).size(), 1u);
        const RecordedDraw& quad = _device->draws[0];
        ASSERT_EQ(quad.indexCount, kQuadIndices);
        EXPECT_EQ(FrontTriangles(quad), 2u);
        // Head on and upright: each corner of the texture is in the same corner of the picture
        const Mat4 transform = quad.ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection * quad.InstanceAs<InstanceData>(0).model;
        const Vector<std::byte>& bytes = static_cast<const RecordedGpuBuffer*>(quad.vertexBuffer)->GetBytes();
        for (size_t offset = 0; offset + sizeof(Vertex3D) <= bytes.size(); offset += sizeof(Vertex3D)) {
            Vertex3D vertex;
            std::memcpy(&vertex, bytes.data() + offset, sizeof(vertex));
            const Vec4 clip = transform * Vec4{vertex.position.x, vertex.position.y, vertex.position.z, 1.0f};
            EXPECT_EQ(clip.x > 0.0f, vertex.uv.x > 0.5f);
            EXPECT_EQ(clip.y > 0.0f, vertex.uv.y < 0.5f);
        }

        preview.SetShape(MaterialPreviewShape::Sphere);
        ASSERT_EQ(Draw(preview).size(), 1u);
        EXPECT_EQ(_device->draws[0].indexCount, sphere);
    }

    TEST_F(MaterialPreviewTest, ASwapWaitsForTheGpuAndKeepsTheTarget) {
        MaterialPreview preview(PoolString::Intern(kMaterial));
        const IRenderTarget* const target = preview.Render(*_renderer, {});
        ASSERT_NE(target, nullptr) << String(preview.GetProblem()).c_str();

        const uint32_t waits = _renderer->waitIdleCalls;
        preview.SetShape(MaterialPreviewShape::Cube);
        EXPECT_EQ(_renderer->waitIdleCalls, waits + 1);
        EXPECT_EQ(preview.Render(*_renderer, {}), target);
        EXPECT_EQ(_targets.asked, 1);
    }

    TEST_F(MaterialPreviewTest, AChangeOfTheMaterialShowsAtTheNextRender) {
        MaterialPreview preview(PoolString::Intern(kMaterial));
        ASSERT_EQ(Draw(preview).size(), 1u);
        const Vector<std::byte> before = _device->draws[0].constants[static_cast<size_t>(ConstantsSlot::Draw)];
        ASSERT_EQ(before.size(), kBlockBytes);
        EXPECT_EQ(_device->draws[0].pipeline->GetDesc().cullMode, CullMode::Back);

        ASSERT_TRUE(_material->SetParameter("speed"_intern, {5.0f}));
        ASSERT_EQ(Draw(preview).size(), 1u);
        EXPECT_NE(_device->draws[0].constants[static_cast<size_t>(ConstantsSlot::Draw)], before);

        MaterialAsset asset = SurfaceAsset();
        asset.cull = CullMode::None;
        _material->Reload(asset);
        ASSERT_EQ(Draw(preview).size(), 1u);
        EXPECT_EQ(_device->draws[0].pipeline->GetDesc().cullMode, CullMode::None);
    }

    TEST_F(MaterialPreviewTest, AReplacedShaderShowsAtTheNextRenderWithItsBlock) {
        MaterialPreview preview(PoolString::Intern(kMaterial));
        ASSERT_EQ(Draw(preview).size(), 1u);

        CoreManager::GetShaderLibrary().Replace(MakeSurfaceShader(kWiderBlockBytes));

        ASSERT_EQ(Draw(preview).size(), 1u);
        EXPECT_EQ(_device->draws[0].pipeline->GetDesc().shader.ToStringView(), kShader);
        EXPECT_EQ(_device->draws[0].constants[static_cast<size_t>(ConstantsSlot::Draw)].size(), kWiderBlockBytes);
        CoreManager::GetShaderLibrary().Replace(MakeSurfaceShader(kBlockBytes));
    }

    TEST_F(MaterialPreviewTest, APickedModelIsDrawnWithTheMaterialOnEverySurface) {
        MaterialAsset asset = SurfaceAsset();
        asset.cull = CullMode::None;
        _material->Reload(asset);
        MaterialPreview preview(PoolString::Intern(kMaterial));
        preview.SetModelPath(PoolString::Intern(kSample));
        preview.SetShape(MaterialPreviewShape::Model);

        // The plate by the material's shader; the bar is skinned, so by the engine's in the material's state
        ASSERT_EQ(Draw(preview).size(), 2u);
        size_t own = 0;
        size_t skinned = 0;
        for (const RecordedDraw& draw : _device->draws) {
            EXPECT_EQ(draw.pipeline->GetDesc().cullMode, CullMode::None);
            own += draw.pipeline->GetDesc().shader.ToStringView() == kShader ? 1 : 0;
            skinned += draw.storageBytes.empty() ? 0 : 1;
        }
        EXPECT_EQ(own, 1u);
        EXPECT_EQ(skinned, 1u);
    }

    TEST_F(MaterialPreviewTest, APickedModelStandsInItsRestPose) {
        ModelData data;
        data.meshes.emplace_back().primitives.emplace_back().mesh = MakeUnitCube();
        data.nodes.emplace_back().mesh = 0u;
        ModelClip& clip = data.clips.emplace_back();
        ModelChannel& channel = clip.channels.emplace_back();
        channel.times = {0.0f};
        channel.values = {Vec4{5.0f, 0.0f, 0.0f, 0.0f}};
        Put(kMadeModel, ModelResource::Create(PoolString::Intern(kMadeModel), std::move(data)));
        MaterialPreview preview(PoolString::Intern(kMaterial));
        preview.SetShape(MaterialPreviewShape::Model);

        preview.SetModelPath(PoolString::Intern(kMadeModel));
        ASSERT_EQ(Draw(preview).size(), 1u);
        ExpectVecNear(_device->draws[0].InstanceAs<InstanceData>(0).model.TransformPoint({}), {});
    }

    TEST_F(MaterialPreviewTest, TheGivenLightsReachTheFrameAndCastNoShadow) {
        MaterialPreview preview(PoolString::Intern(kMaterial));
        Lights3D lights;
        lights.light.direction = {1.0f, 0.0f, 0.0f};
        lights.light.color = {255, 0, 0, 255};
        lights.light.intensity = 2.0f;
        lights.light.shadow = DirectionalShadow{};
        lights.ambient.intensity = 0.5f;

        ASSERT_EQ(Draw(preview, lights).size(), 1u);
        EXPECT_EQ(_device->CountCommands(GpuCommandKind::BeginPass), 1u) << "no pass of a shadow map";
        const FrameConstants frame = _device->draws[0].ConstantsAs<FrameConstants>(ConstantsSlot::Frame);
        ExpectVecNear({frame.lightDirection.x, frame.lightDirection.y, frame.lightDirection.z}, {-1.0f, 0.0f, 0.0f});
        EXPECT_EQ(frame.lightColor.x, 2.0f);
        EXPECT_EQ(frame.lightColor.y, 0.0f);
        EXPECT_EQ(frame.ambientColor.x, 0.5f);

        // Turning the view leaves the light where it is in the world
        preview.Turn(1.0f, 0.0f);
        ASSERT_EQ(Draw(preview, lights).size(), 1u);
        EXPECT_EQ(_device->draws[0].ConstantsAs<FrameConstants>(ConstantsSlot::Frame).lightDirection.x, frame.lightDirection.x);
    }

    TEST_F(MaterialPreviewTest, WhatCannotBeShownIsASentence) {
        MaterialPreview missing("test_material_preview/missing.material.xml"_intern);
        EXPECT_EQ(missing.Render(*_renderer, {}), nullptr);
        EXPECT_EQ(missing.GetProblem(), MaterialPreview::kNoMaterial);

        MaterialPreview preview(PoolString::Intern(kMaterial));
        preview.SetShape(MaterialPreviewShape::Model);
        EXPECT_EQ(preview.Render(*_renderer, {}), nullptr);
        EXPECT_EQ(preview.GetProblem(), MaterialPreview::kNoModel);

        preview.SetModelPath("test_material_preview/missing.glb"_intern);
        EXPECT_EQ(preview.Render(*_renderer, {}), nullptr);
        EXPECT_EQ(preview.GetProblem(), ModelPreview::kNotLoaded);
        EXPECT_EQ(_device->CountCommands(GpuCommandKind::BeginPass), 0u);

        preview.SetShape(MaterialPreviewShape::Cube);
        const IntrusivePtr<TargetRenderer> flat = MakeRenderer({});
        EXPECT_EQ(preview.Render(*flat, {}), nullptr);
        EXPECT_TRUE(Contains(preview.GetProblem(), "cannot draw in 3D")) << String(preview.GetProblem()).c_str();
    }

    TEST_F(MaterialPreviewTest, ASpriteMaterialIsDrawnFlatOnAGeneratedPictureWithTheValuesOfTheView) {
        const IntrusivePtr<MaterialResource> material = PutSpriteMaterial();
        _renderer->canDrawMaterials = true;
        LogRecorder log;
        MaterialPreview preview(PoolString::Intern(kSpriteMaterial));
        ASSERT_TRUE(preview.IsSpriteMaterial());
        preview.SetValues({0.5f, 0.25f, 0.0f, 1.0f});

        const DrawCall draw = DrawPicture(preview);
        EXPECT_EQ(draw.material, material.Get());
        ASSERT_FALSE(draw.data.empty());
        EXPECT_EQ(draw.data.front().values, preview.GetValues());
        EXPECT_EQ(_renderer->passes, 1);
        EXPECT_EQ(_renderer->bound, nullptr) << "the back buffer is the target again";
        EXPECT_TRUE(_device->draws.empty()) << "nothing of it is drawn in 3D";
        EXPECT_TRUE(preview.GetNote().empty());
        const auto* const picture = static_cast<const RecordedTexture*>(draw.texture);
        ASSERT_NE(picture, nullptr);
        const Vector<uint8_t>& pixels = picture->GetPixels();
        const auto side = static_cast<size_t>(picture->GetWidth());
        EXPECT_EQ(pixels[3], 0u) << "room around the opaque part, for what a shader draws outside it";
        EXPECT_EQ(pixels[(side * side / 2 + side / 2) * 4 + 3], 255u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"surface shader"}), 0u);
    }

    TEST_F(MaterialPreviewTest, AskingASurfaceMaterialWhetherItDrawsSpritesSaysNothing) {
        LogRecorder log;
        MaterialPreview preview(PoolString::Intern(kMaterial));

        EXPECT_FALSE(preview.IsSpriteMaterial());
        ASSERT_EQ(Draw(preview).size(), 1u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no sprite shader"}), 0u);
    }

    TEST_F(MaterialPreviewTest, ARendererWithoutMaterialsShowsThePlainPictureAndSaysSo) {
        PutSpriteMaterial();
        MaterialPreview preview(PoolString::Intern(kSpriteMaterial));

        EXPECT_NE(preview.Render(*_renderer, {}), nullptr) << String(preview.GetProblem()).c_str();
        EXPECT_EQ(preview.GetNote(), MaterialPreview::kNoMaterials);
        ASSERT_EQ(_renderer->calls.size(), 1u);
        EXPECT_EQ(_renderer->calls.front().material, nullptr);
    }

    TEST_F(MaterialPreviewTest, APickedPictureTakesThePlaceOfTheGeneratedOneInItsProportions) {
        PutSpriteMaterial();
        const Vector<uint8_t> texels(4 * 2 * 4, 255);
        const IntrusivePtr<ITexture> picked = _renderer->CreateTexture(texels.data(), 4, 2);
        Put(kPicked, picked);
        _renderer->canDrawMaterials = true;
        MaterialPreview preview(PoolString::Intern(kSpriteMaterial));
        preview.SetPicturePath(PoolString::Intern(kPicked));

        const DrawCall draw = DrawPicture(preview);
        EXPECT_EQ(draw.texture, picked.Get());
        constexpr float kSide = static_cast<float>(MaterialPreview::kSpriteSide);
        EXPECT_EQ(draw.rect.w, kSide);
        EXPECT_EQ(draw.rect.h, kSide * 0.5f);
        EXPECT_EQ(draw.rect.y, kSide * 0.25f);
    }

    TEST_F(MaterialPreviewTest, AWarmRenderOfASpriteMaterialAllocatesNothing) {
        PutSpriteMaterial();
        _renderer->canDrawMaterials = true;
        MaterialPreview preview(PoolString::Intern(kSpriteMaterial));
        DrawPicture(preview);
        DrawPicture(preview);

        ExpectNoAllocations([&] {
            _renderer->ClearCalls();
            preview.SetValues({0.75f, 0.0f, 0.0f, 0.0f});
            EXPECT_TRUE(preview.IsSpriteMaterial());
            EXPECT_NE(preview.Render(*_renderer, {}), nullptr);
        });
    }

    TEST_F(MaterialPreviewTest, AWarmRenderAllocatesNothingAfterAChangeToo) {
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        const IntrusivePtr<TargetRenderer> renderer = MakeRenderer(quiet);
        MaterialPreview preview(PoolString::Intern(kMaterial));
        preview.SetModelPath(PoolString::Intern(kSample));
        preview.SetShape(MaterialPreviewShape::Model);
        const Lights3D lights;
        ASSERT_NE(preview.Render(*renderer, lights), nullptr) << String(preview.GetProblem()).c_str();

        MaterialAsset asset = SurfaceAsset();
        asset.parameters[0].x = 3.0f;
        _material->Reload(asset);
        const PoolString speed = "speed"_intern;
        ExpectNoAllocations([&] {
            EXPECT_NE(preview.Render(*renderer, lights), nullptr);
            EXPECT_TRUE(_material->SetParameter(speed, {7.0f}));
            preview.Turn(0.1f, 0.1f);
            EXPECT_NE(preview.Render(*renderer, lights), nullptr);
        });
    }

}  // namespace BECore::Tests
