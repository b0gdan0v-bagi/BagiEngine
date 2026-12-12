#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AllocCheck.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A lit material of a sprite (the top left quarter of its file) and a normal map
        constexpr StringView kLit = R"(<Material cull="None">
  <parameters>
    <item name="tint" x="0.5019608" y="1" z="0" w="0.5019608"/>
    <item name="normalScale" x="2"/>
    <item name="alphaCutoff" x="0.25"/>
  </parameters>
  <textures>
    <item name="baseColor" spriteId="MaterialBase"/>
    <item name="normalMap" spriteId="MaterialNormal"/>
  </textures>
</Material>)";

        constexpr Vec4 kTopLeftQuarter{0.0f, 0.0f, 0.5f, 0.5f};

        Vec4 UvOf(const Material& material) {
            return {material.uvRect.x, material.uvRect.y, material.uvRect.w, material.uvRect.h};
        }

        uint32_t Packed(const Color& color) {
            return (uint32_t{color.r} << 24) | (uint32_t{color.g} << 16) | (uint32_t{color.b} << 8) | color.a;
        }

        float FloatAt(Span<const uint8_t> block, size_t offset) {
            float value = 0.0f;
            std::memcpy(&value, block.data() + offset, sizeof(value));
            return value;
        }

    }  // namespace

    class MaterialResourceTest : public MountedFolderTest {
    protected:
        MaterialResourceTest() : MountedFolderTest("materialtest") {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
        }

        void TearDown() override {
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
            MountedFolderTest::TearDown();
        }

        IntrusivePtr<MaterialResource> Load(const char* fileName, StringView text) const {
            WriteFile(_dir / fileName, text);
            return CoreManager::GetResourceManager().Load<MaterialResource>(VirtualPath(fileName)).GetPtr();
        }

        const EvictProbeSprite _sprite{"MaterialBase"};
        const EvictProbeSprite _normalSprite{"MaterialNormal"};
    };

    TEST_F(MaterialResourceTest, TheCompoundSuffixIsAMaterialAndNotAnXmlFile) {
        const IntrusivePtr<MaterialResource> material = Load("a.material.xml", kLit);
        ASSERT_TRUE(material);
        EXPECT_EQ(material->GetState(), ResourceState::Loaded);
        EXPECT_EQ(material->GetTypeName(), "MaterialResource"_intern);
        EXPECT_EQ(material->GetAsset().cull, CullMode::None);
        EXPECT_EQ(material->GetAsset().textures.size(), 2u);
    }

    TEST_F(MaterialResourceTest, ABadFileIsFailedSaysWhyOnceAndLeavesASurfaceAsItIs) {
        LogRecorder log;
        const IntrusivePtr<MaterialResource> material = Load("bad.material.xml", R"(<Material colour="red"/>)");
        ASSERT_TRUE(material);
        const auto again = CoreManager::GetResourceManager().Load<MaterialResource>(VirtualPath("bad.material.xml"));
        LogEvent::Flush();

        EXPECT_EQ(material->GetState(), ResourceState::Failed);
        EXPECT_EQ(again.Get(), material.Get());
        EXPECT_EQ(log.Count(LogLevel::Error, {"bad.material.xml", "colour"}), 1u);

        Material surface;
        surface.tint = Color{1, 2, 3, 4};
        material->Apply(surface);
        EXPECT_EQ(surface.asset, nullptr);
        EXPECT_EQ(Packed(surface.tint), Packed(Color{1, 2, 3, 4}));
    }

    TEST_F(MaterialResourceTest, LoadingAsksNothingOfTheShaderOrTheTexturesAndPreparingSaysOnce) {
        LogRecorder log;
        const IntrusivePtr<MaterialResource> material =
            Load("lost.material.xml", R"(<Material shader="NoLayerHasThis"><textures><item name="baseColor" spriteId="NoSuchSprite"/></textures></Material>)");
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoLayerHasThis"}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoSuchSprite"}), 0u);

        material->Prepare();
        material->Prepare();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoLayerHasThis"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoSuchSprite"}), 1u);
    }

    TEST_F(MaterialResourceTest, ApplyFillsTheLitSurface) {
        const IntrusivePtr<MaterialResource> material = Load("lit.material.xml", kLit);
        Material surface;
        surface.tint = Color{255, 128, 255, 255};
        material->Apply(surface);

        EXPECT_EQ(surface.asset, material.Get());
        EXPECT_EQ(Packed(surface.tint), Packed(Color{128, 128, 0, 128}));
        ASSERT_TRUE(surface.texture);
        ASSERT_TRUE(surface.normalMap);
        EXPECT_EQ(surface.texture.Get(), material->FindTexture("baseColor"_intern));
        EXPECT_EQ(UvOf(surface), kTopLeftQuarter);
        EXPECT_EQ(surface.normalScale, 2.0f);
        EXPECT_EQ(surface.alphaCutoff, 0.25f);
        EXPECT_TRUE(surface.doubleSided);
        EXPECT_TRUE(material->GetShader().Empty());
    }

    TEST_F(MaterialResourceTest, ATextureAlreadyThereWins) {
        const IntrusivePtr<MaterialResource> material = Load("lit.material.xml", kLit);
        Material surface;
        surface.texture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        const ITexture* const own = surface.texture.Get();
        material->Apply(surface);

        EXPECT_EQ(surface.texture.Get(), own);
        EXPECT_EQ(UvOf(surface), (Vec4{0.0f, 0.0f, 1.0f, 1.0f}));
    }

    TEST_F(MaterialResourceTest, ANormalMapInAnotherPartThanTheColourIsLeftOut) {
        const IntrusivePtr<MaterialResource> mixed = Load("mixed.material.xml", R"(<Material><textures>
  <item name="baseColor" spriteId="MaterialBase"/>
  <item name="normalMap" texturePath="evictprobe/MaterialNormal.evictprobe"/>
</textures></Material>)");
        const IntrusivePtr<MaterialResource> bumps = Load("bumps.material.xml", R"(<Material><textures><item name="normalMap" spriteId="MaterialNormal"/></textures></Material>)");

        // The colour is the material's sprite part, the normal map a whole file
        Material surface;
        mixed->Apply(surface);
        EXPECT_EQ(UvOf(surface), kTopLeftQuarter);
        EXPECT_FALSE(surface.normalMap);

        // The colour is a whole texture that was there, the normal map a sprite part
        Material whole;
        whole.texture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        bumps->Apply(whole);
        EXPECT_EQ(UvOf(whole), (Vec4{0.0f, 0.0f, 1.0f, 1.0f}));
        EXPECT_FALSE(whole.normalMap);

        // The same part serves both, and without a colour the part is the normal map's
        Material same = whole;
        same.uvRect = {0.0f, 0.0f, 0.5f, 0.5f};
        bumps->Apply(same);
        EXPECT_TRUE(same.normalMap);
        Material bare;
        bumps->Apply(bare);
        EXPECT_TRUE(bare.normalMap);
        EXPECT_EQ(UvOf(bare), kTopLeftQuarter);
    }

    TEST_F(MaterialResourceTest, AMissingShaderLeavesTheLitSurfaceWithTheTextures) {
        const IntrusivePtr<MaterialResource> material = Load("gone.material.xml", R"(<Material shader="NoLayerHasThisEither">
  <parameters><item name="tint" x="0" y="0" z="0"/></parameters>
  <textures><item name="baseColor" spriteId="MaterialBase"/></textures>
</Material>)");
        Material surface;
        material->Apply(surface);

        EXPECT_TRUE(material->GetShader().Empty());
        EXPECT_EQ(Packed(surface.tint), Packed(Color{255, 255, 255, 255}));
        EXPECT_TRUE(surface.texture);
    }

    TEST_F(MaterialResourceTest, AnotherShaderTakesItsValuesInItsBlock) {
        CompiledShader shader;
        shader.name = "MaterialResourceWater";
        shader.reflection.drawConstantsSize = 32;
        shader.reflection.parameters = {{.name = "tint", .offset = 0, .components = 4, .color = true}, {.name = "speed", .offset = 16, .components = 1, .defaultValue = {3.0f}}};
        shader.reflection.textureNames = {"baseColor", "foam"};
        shader.reflection.textureSlots = 2;
        CoreManager::GetShaderLibrary().Add(std::move(shader));

        const IntrusivePtr<MaterialResource> material = Load("water.material.xml", R"(<Material shader="MaterialResourceWater">
  <parameters><item name="tint" x="1" y="0.5" z="0"/></parameters>
  <textures><item name="foam" texturePath="evictprobe/MaterialFoam.evictprobe"/></textures>
</Material>)");
        Material surface;
        surface.tint = Color{10, 20, 30, 40};
        material->Apply(surface);

        EXPECT_EQ(material->GetShader(), "MaterialResourceWater"_intern);
        EXPECT_EQ(Packed(surface.tint), Packed(Color{10, 20, 30, 40}));
        EXPECT_FALSE(surface.texture);
        EXPECT_NE(material->FindTexture("foam"_intern), nullptr);
        EXPECT_EQ(material->FindTexture("baseColor"_intern), nullptr);
        ASSERT_EQ(material->GetConstants().size(), 32u);
        EXPECT_FLOAT_EQ(FloatAt(material->GetConstants(), 4), SrgbUnitToLinear(0.5f));
        EXPECT_EQ(FloatAt(material->GetConstants(), 16), 3.0f);

        // The first use of a literal fills the pool, which is not what is counted
        const PoolString speed = "speed"_intern;
        ExpectNoAllocations([&] {
            material->Prepare();
            material->Apply(surface);
            EXPECT_TRUE(material->SetParameter(speed, {5.0f}));
        });
        EXPECT_EQ(FloatAt(material->GetConstants(), 16), 5.0f);
        EXPECT_FALSE(material->SetParameter("unheardOf"_intern, {1.0f}));
    }

}  // namespace BECore::Tests
