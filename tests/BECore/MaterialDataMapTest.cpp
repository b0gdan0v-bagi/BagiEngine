// The maps of a material file that hold numbers load as data, as the same maps of a model do

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelRenderData.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/DataTexturePath.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/ImageLoadJob.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPictureExtension = ".datamapprobe";
        constexpr const char* kPictureName = "map.datamapprobe";

        /// A texture file of an extension of its own that is read as a backend reads a picture, into a texture that keeps what it was read as
        class ReadPictureLoader : public IResourceLoader {
        public:
            [[nodiscard]] bool CanLoad(StringView extension) const override {
                return extension == kPictureExtension;
            }

            Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
                co_return LoadSync(path);
            }

            IntrusivePtr<IResource> LoadSync(PoolString path) override {
                const auto image = ReadTextureImage(path, MakeTextureLoadOptions(path));
                if (!image) {
                    ADD_FAILURE() << image.error().c_str();
                    return {};
                }
                const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
                return New<RecordedTexture>(rgba.image.pixels, rgba.image.width, rgba.image.height, TextureMips::Full(), rgba.chain.GetContent());
            }
        };

        const RecordedTexture& Recorded(const IntrusivePtr<ITexture>& texture) {
            return *static_cast<const RecordedTexture*>(texture.Get());
        }

    }  // namespace

    class MaterialDataMapTest : public MountedFolderTest {
    protected:
        MaterialDataMapTest() : MountedFolderTest("materialdatamaptest"), _sample(LoadSample()) {}

        static void SetUpTestSuite() {
            MountedFolderTest::SetUpTestSuite();
            CoreManager::GetResourceManager().RegisterLoader(New<ReadPictureLoader>());
        }

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
            const ModelImage& image = _sample.images[NormalImageOfSample()];
            WriteFile(_dir / kPictureName, StringView(reinterpret_cast<const char*>(image.bytes.data()), image.bytes.size()));
        }

        void TearDown() override {
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
            MountedFolderTest::TearDown();
        }

        static ModelData LoadSample() {
            const Vector<uint8_t> bytes = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
            return Require(ImportGlb({bytes.data(), bytes.size()}));
        }

        [[nodiscard]] uint32_t NormalImageOfSample() const {
            for (const ModelMaterial& material : _sample.materials) {
                if (material.normalImage) {
                    return *material.normalImage;
                }
            }
            ADD_FAILURE() << "the sample has no normal map";
            return 0;
        }

        IntrusivePtr<MaterialResource> Load(StringView text) const {
            WriteFile(_dir / "surface.material.xml", text);
            return CoreManager::GetResourceManager().Load<MaterialResource>(VirtualPath("surface.material.xml")).GetPtr();
        }

        /// A material that names the one picture in the three data slots and in the two colour ones
        [[nodiscard]] String EverySlot() const {
            const String file = VirtualPath(kPictureName);
            return Format(R"(<Material><textures>
    <item name="baseColor" texturePath="{0}"/>
    <item name="normalMap" texturePath="{0}"/>
    <item name="metallicRoughnessMap" texturePath="{0}"/>
    <item name="occlusionMap" texturePath="{0}"/>
    <item name="emissiveMap" texturePath="{0}"/>
</textures></Material>)",
                          file);
        }

        const ModelData _sample;
    };

    TEST_F(MaterialDataMapTest, TheDataMapsOfAFileAreWhatTheSameMapOfAModelIs) {
        RecordingRenderer renderer;
        renderer.SetGpuDevice(New<RecordingGpuDevice>());
        renderer.SetImageDecoder(&DecodePngOrJpegImage);
        const auto model = Require(ModelRenderData::Create(renderer, _sample));
        const IntrusivePtr<ITexture> ofModel = model->Meshes()[0][0].material.normalMap;
        ASSERT_TRUE(ofModel);

        const IntrusivePtr<MaterialResource> material = Load(EverySlot());
        Material surface;
        material->Apply(surface);

        ASSERT_TRUE(surface.texture && surface.normalMap && surface.metallicRoughnessMap && surface.occlusionMap && surface.emissiveMap);
        EXPECT_EQ(Recorded(surface.normalMap).GetContent(), Recorded(ofModel).GetContent());
        EXPECT_EQ(Recorded(surface.normalMap).GetContent(), TexelContent::Data);
        EXPECT_EQ(Recorded(surface.normalMap).GetPixels(), Recorded(ofModel).GetPixels());
        EXPECT_EQ(surface.metallicRoughnessMap.Get(), surface.normalMap.Get());
        EXPECT_EQ(surface.occlusionMap.Get(), surface.normalMap.Get());
        // One file as colour too: a texture of its own
        EXPECT_EQ(Recorded(surface.texture).GetContent(), TexelContent::Color);
        EXPECT_NE(surface.texture.Get(), surface.normalMap.Get());
        EXPECT_EQ(surface.emissiveMap.Get(), surface.texture.Get());
    }

    TEST_F(MaterialDataMapTest, ADataMapOfASpriteIsDataOverThePartOfTheSprite) {
        SpriteEntry sprite;
        sprite.name = "MaterialDataMapSprite"_intern;
        sprite.texturePath = PoolString::Intern(VirtualPath(kPictureName));
        const IntrusivePtr<ITexture> whole = CoreManager::GetResourceManager().Load<ITexture>(sprite.texturePath.ToStringView()).GetPtr();
        ASSERT_TRUE(whole);
        sprite.srcRect = {0.0f, 0.0f, whole->GetWidth() / 2.0f, whole->GetHeight() / 2.0f};
        CoreManager::GetTextureLibrary().AddOrUpdate(sprite);

        const IntrusivePtr<MaterialResource> material = Load(R"(<Material><textures><item name="normalMap" spriteId="MaterialDataMapSprite"/></textures></Material>)");
        Material surface;
        material->Apply(surface);
        CoreManager::GetTextureLibrary().Remove(sprite.name);

        ASSERT_TRUE(surface.normalMap);
        EXPECT_EQ(Recorded(surface.normalMap).GetContent(), TexelContent::Data);
        EXPECT_EQ(surface.uvRect.w, 0.5f);
        EXPECT_EQ(surface.uvRect.h, 0.5f);
    }

    TEST_F(MaterialDataMapTest, TheAssetsNameTheKeyEachSlotLoads) {
        Vector<PoolString> assets;
        Load(EverySlot())->CollectAssets(assets);

        const PoolString colour = PoolString::Intern(VirtualPath(kPictureName));
        const PoolString data = PoolString::Intern(DataTexturePath(VirtualPath(kPictureName)));
        const Vector<PoolString> expected{colour, data, data, data, colour};
        EXPECT_EQ(assets, expected);
    }

}  // namespace BECore::Tests
