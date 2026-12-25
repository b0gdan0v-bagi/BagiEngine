#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelRenderData.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kImageSide = 2;
        constexpr uint8_t kFileAlpha = 64;

        /// An image of a built model: its first byte says what the decoder of the fixture answers
        constexpr uint8_t kPlainImage = 0;
        constexpr uint8_t kBrokenImage = 1;
        constexpr uint8_t kHugeImage = 2;

        class ModelRenderDataTest : public ::testing::Test {
        protected:
            ModelRenderDataTest() : _device(New<RecordingGpuDevice>()) {
                _renderer.SetGpuDevice(_device);
                _renderer.SetImageDecoder([this](Span<const uint8_t> encoded, uint32_t maxSide) -> std::expected<PixelBuffer, String> {
                    ++_decodes;
                    EXPECT_EQ(maxSide, kMaxModelImageSide);
                    if (encoded[0] == kBrokenImage) {
                        return std::unexpected(String("broken"));
                    }
                    PixelBuffer pixels{kImageSide, kImageSide, Vector<uint8_t>(kImageSide * kImageSide * 4, kFileAlpha)};
                    if (encoded[0] == kHugeImage) {
                        // Never read: with the images before it, it is past the texels of a model
                        pixels.width = kMaxModelImageSide;
                        pixels.height = kMaxModelImageSide;
                    }
                    return pixels;
                });
            }

            static uint32_t AddImage(ModelData& model, uint8_t kind) {
                model.images.push_back(ModelImage{ModelImageFormat::Png, Vector<uint8_t>{kind}});
                return static_cast<uint32_t>(model.images.size() - 1);
            }

            /// A mesh of one triangle with @p material, shown by a node of its own
            static void AddTriangle(ModelData& model, const ModelMaterial& material, bool skinned = false) {
                ModelPrimitive primitive;
                primitive.mesh.vertices.resize(3);
                primitive.mesh.indices = {0, 1, 2};
                if (skinned) {
                    primitive.influences.resize(3, ModelSkinInfluence{{0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}});
                }
                primitive.material = static_cast<uint32_t>(model.materials.size());
                model.materials.push_back(material);
                ModelNode node;
                node.mesh = static_cast<uint32_t>(model.meshes.size());
                model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
                model.nodes.push_back(std::move(node));
            }

            /// Null with a failure when the model was refused
            IntrusivePtr<ModelRenderData> Make(const ModelData& model) {
                std::expected<IntrusivePtr<ModelRenderData>, String> made = ModelRenderData::Create(_renderer, model);
                if (!made) {
                    ADD_FAILURE() << made.error().c_str();
                    return {};
                }
                return *made;
            }

            static const RecordedTexture* Recorded(const IntrusivePtr<ITexture>& texture) {
                return static_cast<const RecordedTexture*>(texture.Get());
            }

            RecordingRenderer _renderer;
            IntrusivePtr<RecordingGpuDevice> _device;
            int _decodes = 0;
        };

        Vec3 MoveOf(const Mat4& matrix) {
            return (matrix * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).XYZ();
        }

        /// DecodeImage() of the fixture as the pool has it: no renderer
        std::expected<PixelBuffer, String> DecodeAhead(Span<const uint8_t> encoded, uint32_t /*maxSide*/) {
            if (encoded[0] == kBrokenImage) {
                return std::unexpected(String("broken"));
            }
            return PixelBuffer{kImageSide, kImageSide, Vector<uint8_t>(kImageSide * kImageSide * 4, kFileAlpha)};
        }

    }  // namespace

    TEST_F(ModelRenderDataTest, TheSampleHasASkinnedBarARigidPlateAndATextureOfEachKind) {
        const Vector<uint8_t> bytes = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
        const ModelData model = Require(ImportGlb({bytes.data(), bytes.size()}));
        _renderer.SetImageDecoder(&DecodePngOrJpegImage);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);
        ASSERT_EQ(data->Meshes().size(), 2u);
        const ModelRenderPrimitive& bar = At(At(data->Meshes(), 0), 0);
        const ModelRenderPrimitive& plate = At(At(data->Meshes(), 1), 0);
        ASSERT_TRUE(bar.skinned && plate.rigid);
        EXPECT_FALSE(bar.rigid);
        EXPECT_FALSE(plate.skinned);
        EXPECT_EQ(bar.skinned->JointCount(), 2u);
        ASSERT_TRUE(bar.material.texture && bar.material.normalMap);
        EXPECT_EQ(Recorded(bar.material.texture)->GetContent(), TexelContent::Color);
        EXPECT_EQ(Recorded(bar.material.normalMap)->GetContent(), TexelContent::Data);
        EXPECT_FALSE(plate.material.texture);
    }

    TEST_F(ModelRenderDataTest, TheAlphaModeDecidesTheTintAlphaTheCutoffAndWhetherTheImageKeepsItsAlpha) {
        ModelData model;
        const uint32_t opaqueImage = AddImage(model, kPlainImage);
        const uint32_t maskImage = AddImage(model, kPlainImage);
        ModelMaterial opaque;
        opaque.baseColorFactor = Vec4{0.25f, 0.5f, 1.0f, 0.5f};
        opaque.baseColorImage = opaqueImage;
        AddTriangle(model, opaque);
        ModelMaterial mask;
        mask.baseColorFactor.w = 0.5f;
        mask.baseColorImage = maskImage;
        mask.alphaMode = ModelAlphaMode::Mask;
        mask.alphaCutoff = 0.25f;
        mask.doubleSided = true;
        mask.normalScale = 0.5f;
        AddTriangle(model, mask);
        ModelMaterial blend;
        blend.alphaMode = ModelAlphaMode::Blend;
        AddTriangle(model, blend);
        ModelMaterial passAll;
        passAll.baseColorFactor.w = 0.5f;
        passAll.alphaMode = ModelAlphaMode::Mask;
        passAll.alphaCutoff = 0.0f;
        AddTriangle(model, passAll);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);
        const auto materialOf = [&data](size_t mesh) -> const Material& { return At(At(data->Meshes(), mesh), 0).material; };

        // The factor is linear and a tint is not; its alpha says nothing for an opaque material
        const Color& tint = materialOf(0).tint;
        EXPECT_EQ(tint.r, LinearToSrgb(0.25f));
        EXPECT_EQ(tint.g, LinearToSrgb(0.5f));
        EXPECT_EQ(tint.b, 255);
        EXPECT_EQ(tint.a, 255);
        EXPECT_EQ(materialOf(0).alphaCutoff, 0.0f);
        ASSERT_TRUE(materialOf(0).texture && materialOf(1).texture);
        EXPECT_EQ(Recorded(materialOf(0).texture)->GetPixels()[3], 255);
        EXPECT_EQ(Recorded(materialOf(1).texture)->GetPixels()[3], kFileAlpha);
        EXPECT_EQ(materialOf(1).tint.a, 128);
        EXPECT_EQ(materialOf(1).alphaCutoff, 0.25f);
        EXPECT_EQ(materialOf(1).normalScale, 0.5f);
        EXPECT_TRUE(materialOf(1).doubleSided);
        EXPECT_FALSE(materialOf(0).doubleSided);
        // Below opaque even with a whole factor, so that it keeps its place in the list
        EXPECT_EQ(materialOf(2).tint.a, 254);
        // A see-through surface writes no depth, so another one behind it is not cut away
        ASSERT_TRUE(materialOf(2).asset && materialOf(0).asset);
        EXPECT_FALSE(materialOf(2).asset->GetAsset().depthWrite);
        EXPECT_TRUE(materialOf(2).asset->KeepsListOrder());
        EXPECT_TRUE(materialOf(0).asset->GetAsset().depthWrite);
        // A mask that lets everything pass would blend with a cutoff of 0
        EXPECT_EQ(materialOf(3).tint.a, 255);
    }

    TEST_F(ModelRenderDataTest, EveryMaterialOfTheModelIsAResourceThatItsInstancesNameAndThatKeepsTheFactors) {
        ModelData model;
        ModelMaterial metal;
        metal.metallicFactor = 0.25f;
        metal.roughnessFactor = 0.5f;
        metal.emissiveFactor = Vec3{1.0f, 0.5f, 0.0f};
        AddTriangle(model, metal);
        AddTriangle(model, ModelMaterial{});
        // A third mesh of the first material, and one of the default material of glTF
        model.meshes.push_back(model.meshes[0]);
        model.meshes.push_back(model.meshes[0]);
        model.meshes.back().primitives[0].material.reset();

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);
        const auto assetOf = [&data](size_t mesh) { return At(At(data->Meshes(), mesh), 0).material.asset; };

        ASSERT_TRUE(assetOf(0) && assetOf(1) && assetOf(3));
        EXPECT_EQ(assetOf(2), assetOf(0));
        EXPECT_NE(assetOf(1), assetOf(0));
        EXPECT_NE(assetOf(3), assetOf(0));
        EXPECT_FALSE(assetOf(0)->HasOwnPipeline()) << "it batches with plain surfaces";
        const Span<const uint8_t> block = assetOf(0)->GetConstants();
        const auto valueOf = [block](StringView name) {
            for (const ShaderParameter& parameter : LitSurfaceReflection().parameters) {
                if (StringView(parameter.name) == name) {
                    Array<float, 3> value{};
                    std::memcpy(value.data(), block.data() + parameter.offset, parameter.components * sizeof(float));
                    return Vec3{value[0], value[1], value[2]};
                }
            }
            ADD_FAILURE() << "no parameter " << String(name).c_str();
            return Vec3{};
        };
        EXPECT_EQ(valueOf("metallicFactor").x, 0.25f);
        EXPECT_EQ(valueOf("roughnessFactor").x, 0.5f);
        EXPECT_EQ(valueOf("emissiveFactor"), Vec3(1.0f, 0.5f, 0.0f));

        // The primitive's own Material carries them for the renderer, and a material that says nothing is the glTF default
        const Material& metalSurface = At(At(data->Meshes(), 0), 0).material;
        EXPECT_EQ(metalSurface.metallic, 0.25f);
        EXPECT_EQ(metalSurface.roughness, 0.5f);
        EXPECT_EQ(metalSurface.emissive, Vec3(1.0f, 0.5f, 0.0f));
        const Material& plainSurface = At(At(data->Meshes(), 1), 0).material;
        EXPECT_EQ(plainSurface.metallic, ModelMaterial{}.metallicFactor);
        EXPECT_EQ(plainSurface.roughness, ModelMaterial{}.roughnessFactor);
        EXPECT_EQ(plainSurface.emissive, ModelMaterial{}.emissiveFactor);
    }

    TEST_F(ModelRenderDataTest, TheMapsOfAMaterialAreTexturesOfTheirKindAndOneImageOfTwoUsesIsOneTexture) {
        ModelData model;
        ModelMaterial material;
        material.metallicRoughnessImage = AddImage(model, kPlainImage);
        material.occlusionImage = material.metallicRoughnessImage;
        material.occlusionStrength = 0.5f;
        material.emissiveImage = AddImage(model, kPlainImage);
        material.emissiveFactor = Vec3{4.0f, 2.0f, 0.0f};
        AddTriangle(model, material);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);

        const Material& surface = At(At(data->Meshes(), 0), 0).material;
        ASSERT_TRUE(surface.metallicRoughnessMap && surface.occlusionMap && surface.emissiveMap);
        EXPECT_EQ(Recorded(surface.metallicRoughnessMap)->GetContent(), TexelContent::Data);
        EXPECT_EQ(Recorded(surface.occlusionMap)->GetContent(), TexelContent::Data);
        EXPECT_EQ(Recorded(surface.emissiveMap)->GetContent(), TexelContent::Color);
        EXPECT_EQ(surface.metallicRoughnessMap.Get(), surface.occlusionMap.Get());
        EXPECT_NE(surface.emissiveMap.Get(), surface.occlusionMap.Get());
        EXPECT_EQ(surface.occlusionStrength, 0.5f);
        EXPECT_EQ(surface.emissive, Vec3(4.0f, 2.0f, 0.0f)) << "a factor over 1 passes through";
        EXPECT_FALSE(surface.normalMap);
        EXPECT_EQ(Recorded(surface.emissiveMap)->GetPixels()[3], 255) << "the emission reads no alpha, so an image only it shows is opaque";
    }

    TEST_F(ModelRenderDataTest, AMaterialOverTheModelThatNamesNoMapKeepsEveryMapOfTheModel) {
        ModelData model;
        ModelMaterial material;
        material.normalImage = AddImage(model, kPlainImage);
        material.metallicRoughnessImage = AddImage(model, kPlainImage);
        material.occlusionImage = AddImage(model, kPlainImage);
        material.occlusionStrength = 0.5f;
        material.emissiveImage = AddImage(model, kPlainImage);
        AddTriangle(model, material);
        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);
        const Material own = At(At(data->Meshes(), 0), 0).material;
        Vector<MeshInstance> instances(1);
        instances[0].material = own;
        const TextureWrapping repeat{TextureWrap::Repeat, TextureWrap::Repeat};
        const TextureWrapping mirror{TextureWrap::Mirror, TextureWrap::Mirror};
        instances[0].material.wraps = {repeat, mirror, repeat, mirror, repeat};
        const SurfaceWraps wraps = instances[0].material.wraps;
        const IntrusivePtr<MaterialResource> plain = MaterialResource::Create("plain"_intern, MaterialAsset{});

        OverrideModelMaterials(*plain, {instances.data(), instances.size()});

        const Material& shown = instances[0].material;
        EXPECT_EQ(shown.asset, plain.Get());
        EXPECT_EQ(shown.normalMap.Get(), own.normalMap.Get());
        EXPECT_EQ(shown.metallicRoughnessMap.Get(), own.metallicRoughnessMap.Get());
        EXPECT_EQ(shown.occlusionMap.Get(), own.occlusionMap.Get());
        EXPECT_EQ(shown.occlusionStrength, 0.5f);
        EXPECT_EQ(shown.emissiveMap.Get(), own.emissiveMap.Get());
        EXPECT_TRUE(shown.wraps == wraps) << "each wrap goes with its map";
    }

    TEST_F(ModelRenderDataTest, TheWrapsOfAMaterialReachTheSurfaceOfItsInstances) {
        ModelData model;
        ModelMaterial material;
        material.baseColorImage = AddImage(model, kPlainImage);
        material.normalImage = AddImage(model, kPlainImage);
        material.metallicRoughnessImage = AddImage(model, kPlainImage);
        material.occlusionImage = material.metallicRoughnessImage;
        material.emissiveImage = material.baseColorImage;
        const TextureWrapping repeat{TextureWrap::Repeat, TextureWrap::Repeat};
        const TextureWrapping mirror{TextureWrap::Mirror, TextureWrap::Mirror};
        const TextureWrapping along{TextureWrap::Repeat, TextureWrap::Clamp};
        material.wraps = {repeat, mirror, along, repeat, mirror};
        AddTriangle(model, material);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);

        EXPECT_TRUE(At(At(data->Meshes(), 0), 0).material.wraps == material.wraps);
    }

    TEST_F(ModelRenderDataTest, AnImageThatTheEmissionAndANormalMapShareBecomesOneTextureOfEachKind) {
        ModelData model;
        ModelMaterial material;
        material.emissiveImage = AddImage(model, kPlainImage);
        material.normalImage = material.emissiveImage;
        AddTriangle(model, material);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);

        const Material& surface = At(At(data->Meshes(), 0), 0).material;
        ASSERT_TRUE(surface.emissiveMap && surface.normalMap);
        EXPECT_EQ(Recorded(surface.emissiveMap)->GetContent(), TexelContent::Color);
        EXPECT_EQ(Recorded(surface.normalMap)->GetContent(), TexelContent::Data);
    }

    TEST_F(ModelRenderDataTest, AFailedImageLeavesOnlyItsMapOut) {
        ModelData model;
        ModelMaterial material;
        material.metallicRoughnessImage = AddImage(model, kBrokenImage);
        material.occlusionImage = AddImage(model, kPlainImage);
        material.emissiveImage = AddImage(model, kPlainImage);
        AddTriangle(model, material);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);

        const Material& surface = At(At(data->Meshes(), 0), 0).material;
        EXPECT_FALSE(surface.metallicRoughnessMap);
        EXPECT_TRUE(surface.occlusionMap);
        EXPECT_TRUE(surface.emissiveMap);
    }

    TEST_F(ModelRenderDataTest, EveryColourByteSurvivesTheWayThroughTheResource) {
        constexpr uint32_t kByteValues = 256;
        ModelData model;
        for (uint32_t value = 0; value < kByteValues; ++value) {
            const float linear = SrgbToLinear(static_cast<uint8_t>(value));
            ModelMaterial material;
            material.alphaMode = ModelAlphaMode::Blend;
            material.baseColorFactor = Vec4{linear, linear, linear, static_cast<float>(value) / 255.0f};
            AddTriangle(model, material);
        }

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);

        for (uint32_t value = 0; value < kByteValues; ++value) {
            const Color& tint = At(At(data->Meshes(), value), 0).material.tint;
            EXPECT_EQ(tint.r, value);
            EXPECT_EQ(tint.a, std::min(value, 254u)) << value;
        }
    }

    TEST_F(ModelRenderDataTest, AMaterialGoesWithoutAnImageThatFailsOrIsPastTheTexelsOfAModel) {
        ModelData model;
        for (const uint8_t kind : {kBrokenImage, kPlainImage, kHugeImage, kPlainImage}) {
            ModelMaterial material;
            material.baseColorImage = AddImage(model, kind);
            AddTriangle(model, material);
        }

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);

        const Array<bool, 4> textured{false, true, false, false};
        for (size_t mesh = 0; mesh < textured.size(); ++mesh) {
            const ModelRenderPrimitive& primitive = At(At(data->Meshes(), mesh), 0);
            EXPECT_EQ(static_cast<bool>(primitive.material.texture), textured[mesh]) << mesh;
            EXPECT_TRUE(primitive.rigid) << mesh;
        }
        // Past the budget nothing more is decoded
        EXPECT_EQ(_decodes, 3);
    }

    TEST_F(ModelRenderDataTest, ImagesDecodedAheadAreUploadedWithNoDecodeAndTheirWarningsAreLoggedThen) {
        ModelData model;
        ModelMaterial shown;
        shown.baseColorImage = AddImage(model, kPlainImage);
        AddTriangle(model, shown);
        ModelMaterial broken;
        broken.baseColorImage = AddImage(model, kBrokenImage);
        AddTriangle(model, broken);
        const LogRecorder log;

        ModelPixels pixels = DecodeModelImages({model.images.data(), model.images.size()}, &DecodeAhead);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"image 1", "broken"}), 0u) << "the decode may run on any thread and logs nothing";
        const auto made = ModelRenderData::Create(_renderer, model, std::move(pixels));
        LogEvent::Flush();

        ASSERT_TRUE(made);
        EXPECT_EQ(_decodes, 0);
        EXPECT_EQ(_renderer.texturesCreated, 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"image 1", "broken"}), 1u);
    }

    TEST_F(ModelRenderDataTest, ARendererWithoutADeviceGetsTheError) {
        RecordingRenderer bare;
        EXPECT_FALSE(ModelRenderData::Create(bare, ModelData{}).has_value());
    }

    TEST_F(ModelRenderDataTest, ASkinnedInstanceTakesTheModelMatrixAndItsPaletteARigidOneItsNodeToo) {
        ModelData model;
        AddTriangle(model, ModelMaterial{}, true);
        AddTriangle(model, ModelMaterial{});
        model.nodes[0].skin = 0;
        model.skins.resize(1);
        // The skinned mesh once more under a node without a skin, which moves it as a whole
        ModelNode unskinned;
        unskinned.mesh = 0;
        model.nodes.push_back(unskinned);

        const IntrusivePtr<ModelRenderData> data = Make(model);
        ASSERT_TRUE(data);
        const Vector<Mat4> world{Mat4::Translation(Vec3{9.0f, 0.0f, 0.0f}), Mat4::Translation(Vec3{0.0f, 2.0f, 0.0f}), Mat4::Translation(Vec3{0.0f, 0.0f, 3.0f})};
        const Vector<Vector<Mat4>> palettes{Vector<Mat4>{Mat4::Identity()}};
        Vector<MeshInstance> instances(1);

        data->AppendInstances(model, {world.data(), world.size()}, {palettes.data(), palettes.size()}, Mat4::Translation(Vec3{1.0f, 0.0f, 0.0f}), instances);

        ASSERT_EQ(instances.size(), 4u);  // behind what was there
        const ModelRenderPrimitive& shared = At(At(data->Meshes(), 0), 0);
        EXPECT_EQ(instances[1].mesh, shared.skinned.Get());
        EXPECT_EQ(MoveOf(instances[1].model), Vec3(1.0f, 0.0f, 0.0f));
        EXPECT_EQ(instances[1].joints.data(), palettes[0].data());
        EXPECT_EQ(instances[1].joints.size(), 1u);
        EXPECT_EQ(instances[2].mesh, At(At(data->Meshes(), 1), 0).rigid.Get());
        EXPECT_EQ(MoveOf(instances[2].model), Vec3(1.0f, 2.0f, 0.0f));
        EXPECT_TRUE(instances[2].joints.empty());
        EXPECT_EQ(instances[3].mesh, shared.rigid.Get());
        EXPECT_EQ(MoveOf(instances[3].model), Vec3(1.0f, 0.0f, 3.0f));
    }

}  // namespace BECore::Tests
