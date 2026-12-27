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

    TEST_F(MaterialResourceTest, ApplyCopiesTheSurfaceFactorsOfTheFileAndAFileThatSaysNothingGivesTheDefaults) {
        const IntrusivePtr<MaterialResource> given = Load("factors.material.xml", R"(<Material>
  <parameters>
    <item name="metallicFactor" x="0.75"/>
    <item name="roughnessFactor" x="0.25"/>
    <item name="emissiveFactor" x="2" y="0.5" z="0"/>
  </parameters>
</Material>)");
        Material surface;
        given->Apply(surface);
        EXPECT_EQ(surface.metallic, 0.75f);
        EXPECT_EQ(surface.roughness, 0.25f);
        EXPECT_EQ(surface.emissive, (Vec3{2.0f, 0.5f, 0.0f}));

        // The material is the content: what the surface held before is replaced, and a file with no word of them is the defaults
        const IntrusivePtr<MaterialResource> silent = Load("silent.material.xml", "<Material/>");
        Material other;
        other.metallic = 0.9f;
        other.roughness = 0.1f;
        other.emissive = {1.0f, 1.0f, 1.0f};
        silent->Apply(other);
        const Material defaults;
        EXPECT_EQ(other.metallic, defaults.metallic);
        EXPECT_EQ(other.roughness, defaults.roughness);
        EXPECT_EQ(other.emissive, defaults.emissive);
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

    TEST_F(MaterialResourceTest, ApplyGivesTheSurfaceTheTranslucencyOfTheFileInPlaceOfItsOwn) {
        const IntrusivePtr<MaterialResource> leaf = Load("leaf.material.xml", R"(<Material><parameters><item name="translucency" x="0.25"/></parameters></Material>)");
        Material surface;
        leaf->Apply(surface);
        EXPECT_EQ(surface.translucency, 0.25f);

        const IntrusivePtr<MaterialResource> silent = Load("silent.material.xml", "<Material/>");
        silent->Apply(surface);
        EXPECT_EQ(surface.translucency, 0.0f);
    }

    TEST_F(MaterialResourceTest, ApplyGivesTheSurfaceTheThreeMapsAndTheOcclusionStrength) {
        const IntrusivePtr<MaterialResource> maps = Load("maps.material.xml", R"(<Material>
  <parameters><item name="occlusionStrength" x="0.25"/></parameters>
  <textures>
    <item name="metallicRoughnessMap" spriteId="MaterialNormal"/>
    <item name="occlusionMap" spriteId="MaterialNormal"/>
    <item name="emissiveMap" spriteId="MaterialNormal"/>
  </textures>
</Material>)");
        Material surface;
        maps->Apply(surface);
        EXPECT_TRUE(surface.metallicRoughnessMap);
        EXPECT_TRUE(surface.occlusionMap);
        EXPECT_TRUE(surface.emissiveMap);
        EXPECT_FALSE(surface.normalMap);
        EXPECT_EQ(surface.occlusionStrength, 0.25f);
        EXPECT_EQ(UvOf(surface), kTopLeftQuarter) << "with no colour the part of the first map is the surface's";
        EXPECT_EQ(surface.emissiveMap.Get(), maps->FindTexture("emissiveMap"_intern));

        const IntrusivePtr<MaterialResource> silent = Load("silent.material.xml", "<Material/>");
        Material plain;
        plain.occlusionStrength = 0.5f;
        silent->Apply(plain);
        EXPECT_FALSE(plain.metallicRoughnessMap);
        EXPECT_FALSE(plain.occlusionMap);
        EXPECT_FALSE(plain.emissiveMap);
        EXPECT_EQ(plain.occlusionStrength, Material{}.occlusionStrength) << "the material is the content, like the other factors";
    }

    TEST_F(MaterialResourceTest, AMapOfTheSurfaceWinsAndAMapInAnotherPartThanTheColourIsLeftOut) {
        const IntrusivePtr<MaterialResource> maps = Load("maps.material.xml", R"(<Material><textures>
  <item name="baseColor" spriteId="MaterialBase"/>
  <item name="metallicRoughnessMap" spriteId="MaterialNormal"/>
  <item name="occlusionMap" texturePath="evictprobe/MaterialNormal.evictprobe"/>
  <item name="emissiveMap" spriteId="MaterialBase"/>
</textures></Material>)");
        // The colour and the sprite maps lie in the same part; the occlusion map is a whole file
        Material surface;
        maps->Apply(surface);
        EXPECT_EQ(UvOf(surface), kTopLeftQuarter);
        EXPECT_FALSE(surface.occlusionMap);
        EXPECT_TRUE(surface.emissiveMap);
        EXPECT_TRUE(surface.metallicRoughnessMap);

        Material owning;
        const IntrusivePtr<ITexture> own = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        owning.occlusionMap = own;
        owning.emissiveMap = own;
        maps->Apply(owning);
        EXPECT_EQ(owning.occlusionMap, own) << "a map the surface has stays";
        EXPECT_EQ(owning.emissiveMap, own);
        EXPECT_TRUE(owning.metallicRoughnessMap);

        // Without a colour, the first map sets the part and the ones lying elsewhere are left out
        const IntrusivePtr<MaterialResource> bare = Load("bare.material.xml", R"(<Material><textures>
  <item name="occlusionMap" texturePath="evictprobe/MaterialNormal.evictprobe"/>
  <item name="emissiveMap" spriteId="MaterialNormal"/>
</textures></Material>)");
        Material fresh;
        bare->Apply(fresh);
        EXPECT_TRUE(fresh.occlusionMap);
        EXPECT_FALSE(fresh.emissiveMap);
        EXPECT_EQ(UvOf(fresh), (Vec4{0.0f, 0.0f, 1.0f, 1.0f}));
    }

    TEST_F(MaterialResourceTest, ApplyGivesTheWrapsOfTheMapsItTakesAlsoAfterAReload) {
        const IntrusivePtr<MaterialResource> road = Load("road.material.xml", R"(<Material><textures>
  <item name="baseColor" texturePath="evictprobe/MaterialBase.evictprobe" wrapU="Repeat"/>
  <item name="normalMap" texturePath="evictprobe/MaterialNormal.evictprobe" wrapV="Mirror"/>
</textures></Material>)");
        const TextureWrapping alongU{TextureWrap::Repeat, TextureWrap::Clamp};
        const TextureWrapping alongV{TextureWrap::Clamp, TextureWrap::Mirror};
        Material fresh;
        road->Apply(fresh);
        EXPECT_EQ(fresh.wraps.baseColor, alongU);
        EXPECT_EQ(fresh.wraps.normal, alongV);

        Material owning;
        owning.texture = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        owning.wraps.baseColor = {TextureWrap::Mirror, TextureWrap::Mirror};
        road->Apply(owning);
        EXPECT_EQ(owning.wraps.baseColor, (TextureWrapping{TextureWrap::Mirror, TextureWrap::Mirror})) << "the texture the surface has stays with its wrap";
        EXPECT_EQ(owning.wraps.normal, alongV);

        MaterialAsset turned = road->GetAsset();
        turned.textures[0].wrapU = TextureWrap::Clamp;
        turned.textures[0].wrapV = TextureWrap::Repeat;
        road->Reload(std::move(turned));
        Material after;
        road->Apply(after);
        EXPECT_EQ(after.wraps.baseColor, (TextureWrapping{TextureWrap::Clamp, TextureWrap::Repeat}));
    }

    TEST_F(MaterialResourceTest, APieceOfAnAtlasIsNotWrapped) {
        const IntrusivePtr<MaterialResource> sprites = Load("sprites.material.xml", R"(<Material><textures>
  <item name="baseColor" spriteId="MaterialBase" wrapU="Repeat"/>
  <item name="normalMap" spriteId="MaterialNormal" wrapV="Repeat"/>
</textures></Material>)");
        Material surface;
        sprites->Apply(surface);
        ASSERT_TRUE(surface.texture);
        ASSERT_TRUE(surface.normalMap);
        EXPECT_TRUE(surface.wraps == SurfaceWraps{});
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
        surface.metallic = 0.5f;
        surface.roughness = 0.5f;
        surface.emissive = {3.0f, 3.0f, 3.0f};
        material->Apply(surface);

        EXPECT_EQ(material->GetShader(), "MaterialResourceWater"_intern);
        EXPECT_EQ(surface.metallic, 0.5f);
        EXPECT_EQ(surface.roughness, 0.5f);
        EXPECT_EQ(surface.emissive, (Vec3{3.0f, 3.0f, 3.0f}));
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

    namespace {

        /// A shader with a colour, a float of default 3 and two textures, as its reflection would say it
        void AddReloadShader(StringView name) {
            CompiledShader shader;
            shader.name = String(name);
            shader.reflection.drawConstantsSize = 32;
            shader.reflection.parameters = {{.name = "tint", .offset = 0, .components = 4, .color = true}, {.name = "speed", .offset = 16, .components = 1, .defaultValue = {3.0f}}};
            shader.reflection.textureNames = {"baseColor", "foam"};
            shader.reflection.textureSlots = 2;
            CoreManager::GetShaderLibrary().Add(std::move(shader));
        }

        MaterialParameter ValueOf(PoolString name, float x) {
            MaterialParameter value;
            value.name = name;
            value.x = x;
            return value;
        }

        MaterialTexture PictureOf(PoolString name, PoolString texturePath) {
            MaterialTexture texture;
            texture.name = name;
            texture.texturePath = texturePath;
            return texture;
        }

    }  // namespace

    TEST_F(MaterialResourceTest, AReloadedValueIsPackedWithoutAskingForTheShaderOrATextureAgain) {
        AddReloadShader("MaterialReloadValues");
        MaterialAsset asset;
        asset.shader = "MaterialReloadValues"_intern;
        asset.textures.push_back(PictureOf("foam"_intern, "evictprobe/MaterialBase.evictprobe"_intern));
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("values.material.xml"_intern, asset);
        material->Prepare();
        const IntrusivePtr<IResource> foam = _sprite.Cached();
        ASSERT_EQ(material->FindTexture("foam"_intern), foam.Get());

        // What a second look would find: another interface under the name, and another texture under the path
        CompiledShader bare;
        bare.name = "MaterialReloadValues";
        CoreManager::GetShaderLibrary().Add(std::move(bare));
        _sprite.Evict();
        asset.parameters.push_back(ValueOf("speed"_intern, 5.0f));
        material->Reload(asset);

        ASSERT_EQ(material->GetConstants().size(), 32u);
        EXPECT_EQ(FloatAt(material->GetConstants(), 16), 5.0f);
        EXPECT_EQ(material->FindTexture("foam"_intern), foam.Get());
        EXPECT_EQ(material->GetAsset(), asset);
    }

    TEST_F(MaterialResourceTest, AnEqualAssetKeepsWhatWasSetAndAStateAloneIsTaken) {
        AddReloadShader("MaterialReloadState");
        MaterialAsset asset;
        asset.shader = "MaterialReloadState"_intern;
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("state.material.xml"_intern, asset);
        ASSERT_TRUE(material->SetParameter("speed"_intern, {7.0f}));

        material->Reload(asset);
        EXPECT_EQ(FloatAt(material->GetConstants(), 16), 7.0f);

        asset.cull = CullMode::None;
        material->Reload(asset);
        Material surface;
        material->Apply(surface);
        EXPECT_TRUE(surface.doubleSided);
        EXPECT_EQ(FloatAt(material->GetConstants(), 16), 3.0f);
    }

    TEST_F(MaterialResourceTest, ANewShaderOrTextureIsResolvedAndLoadedWithinTheCall) {
        AddReloadShader("MaterialReloadShader");
        const IntrusivePtr<RecordedTexture> given = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        MaterialAsset asset;
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("shader.material.xml"_intern, asset);
        material->SetTexture("baseColor"_intern, given);
        material->Prepare();
        ASSERT_TRUE(material->GetShader().Empty());

        asset.shader = "MaterialReloadShader"_intern;
        asset.textures.push_back(PictureOf("foam"_intern, "evictprobe/MaterialBase.evictprobe"_intern));
        material->Reload(asset);
        EXPECT_EQ(material->GetShader(), "MaterialReloadShader"_intern);
        EXPECT_EQ(material->GetConstants().size(), 32u);
        ITexture* const first = material->FindTexture("foam"_intern);
        EXPECT_NE(first, nullptr);

        asset.textures[0].texturePath = "evictprobe/MaterialNormal.evictprobe"_intern;
        material->Reload(asset);
        EXPECT_NE(material->FindTexture("foam"_intern), nullptr);
        EXPECT_NE(material->FindTexture("foam"_intern), first);
        EXPECT_EQ(material->FindTexture("baseColor"_intern), given.Get()) << "a picture that was given stays";

        asset.textures.clear();
        material->Reload(asset);
        EXPECT_EQ(material->FindTexture("foam"_intern), nullptr);
    }

    namespace {

        /// What a reload puts in place of a shader of the name: the float parameters @p names, four bytes each, and the textures @p textures
        void ReplaceShader(StringView name, std::initializer_list<StringView> names, Vector<String> textures = {}) {
            CompiledShader shader;
            shader.name = String(name);
            for (const StringView parameter : names) {
                const auto offset = static_cast<uint32_t>(shader.reflection.parameters.size() * sizeof(float));
                shader.reflection.parameters.push_back({.name = String(parameter), .offset = offset, .components = 1, .defaultValue = {9.0f}});
            }
            shader.reflection.drawConstantsSize = kConstantsAlignment;
            shader.reflection.textureSlots = static_cast<uint32_t>(textures.size());
            shader.reflection.textureNames = std::move(textures);
            CoreManager::GetShaderLibrary().Replace(std::move(shader));
        }

    }  // namespace

    TEST_F(MaterialResourceTest, AReplacedShaderTakesTheValuesByNameAndSaysWhatItLost) {
        ReplaceShader("MaterialFollowValues", {"first", "second", "third"});
        LogRecorder log;
        MaterialAsset asset;
        asset.shader = "MaterialFollowValues"_intern;
        asset.parameters = {ValueOf("first"_intern, 1.0f), ValueOf("third"_intern, 3.0f)};
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("follow.material.xml"_intern, asset);
        material->Prepare();
        ASSERT_TRUE(material->SetParameter("second"_intern, {2.0f}));
        ASSERT_TRUE(material->SetParameter("third"_intern, {33.0f}));

        // Reordered, `first` renamed and `added` new
        ReplaceShader("MaterialFollowValues", {"third", "added", "renamed", "second"});
        LogEvent::Flush();

        ASSERT_EQ(material->GetConstants().size(), kConstantsAlignment);
        EXPECT_EQ(FloatAt(material->GetConstants(), 0), 33.0f);
        EXPECT_EQ(FloatAt(material->GetConstants(), 4), 9.0f);
        EXPECT_EQ(FloatAt(material->GetConstants(), 8), 9.0f);
        EXPECT_EQ(FloatAt(material->GetConstants(), 12), 2.0f);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"follow.material.xml", "first"}), 1u);
        EXPECT_EQ(material->GetAsset(), asset);

        // A name that comes back gets what the file and the program said of it
        ReplaceShader("MaterialFollowValues", {"first"});
        ReplaceShader("MaterialFollowValues", {"second", "first"});
        EXPECT_EQ(FloatAt(material->GetConstants(), 0), 2.0f);
        EXPECT_EQ(FloatAt(material->GetConstants(), 4), 1.0f);
    }

    TEST_F(MaterialResourceTest, AReplacedShaderLoadsTheTexturesItNowNames) {
        ReplaceShader("MaterialFollowTextures", {}, {"foam"});
        const IntrusivePtr<RecordedTexture> given = New<RecordedTexture>(Vector<uint8_t>(4, 255), 1u, 1u);
        MaterialAsset asset;
        asset.shader = "MaterialFollowTextures"_intern;
        asset.textures = {PictureOf("foam"_intern, "evictprobe/MaterialBase.evictprobe"_intern), PictureOf("detail"_intern, "evictprobe/MaterialNormal.evictprobe"_intern)};
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("textures.material.xml"_intern, asset);
        material->SetTexture("mine"_intern, given);
        material->Prepare();
        ASSERT_EQ(material->FindTexture("detail"_intern), nullptr);

        ReplaceShader("MaterialFollowTextures", {}, {"detail"});

        EXPECT_NE(material->FindTexture("detail"_intern), nullptr);
        EXPECT_EQ(material->FindTexture("foam"_intern), nullptr);
        EXPECT_EQ(material->FindTexture("mine"_intern), given.Get());
    }

    TEST_F(MaterialResourceTest, AShaderThatFailedOrThatNoLayerHadIsTakenOnceItBuilds) {
        MaterialAsset asset;
        asset.shader = "MaterialFollowLater"_intern;
        asset.parameters = {ValueOf("speed"_intern, 4.0f)};
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("later.material.xml"_intern, asset);
        material->Prepare();
        ASSERT_TRUE(material->GetShader().Empty());
        ASSERT_FALSE(material->HasOwnPipeline());

        ReplaceShader("MaterialFollowLater", {"speed"});

        EXPECT_EQ(material->GetShader(), "MaterialFollowLater"_intern);
        EXPECT_TRUE(material->HasOwnPipeline());
        EXPECT_EQ(FloatAt(material->GetConstants(), 0), 4.0f);
    }

    TEST_F(MaterialResourceTest, AReloadOfTheAssetDropsWhatWasSetAndFollowsItsNewShader) {
        ReplaceShader("MaterialFollowFirst", {"speed"});
        ReplaceShader("MaterialFollowSecond", {"speed"});
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("swapped.material.xml"_intern, {});
        material->Prepare();
        MaterialAsset asset;
        asset.shader = "MaterialFollowFirst"_intern;
        material->Reload(asset);
        ASSERT_TRUE(material->SetParameter("speed"_intern, {5.0f}));

        asset.shader = "MaterialFollowSecond"_intern;
        material->Reload(asset);
        ReplaceShader("MaterialFollowSecond", {"speed", "added"});

        EXPECT_EQ(material->GetConstants().size(), kConstantsAlignment);
        EXPECT_EQ(FloatAt(material->GetConstants(), 0), 9.0f);
        EXPECT_EQ(FloatAt(material->GetConstants(), 4), 9.0f);
    }

    TEST_F(MaterialResourceTest, ApplyShowsWhatWasSetAndReloadedAfterTheFirstOne) {
        const IntrusivePtr<MaterialResource> material = Load("changed.material.xml", kLit);
        Material before;
        material->Apply(before);
        ASSERT_TRUE(before.normalMap);

        ASSERT_TRUE(material->SetParameter("metallicFactor"_intern, {0.5f}));
        ASSERT_TRUE(material->SetParameter("normalScale"_intern, {4.0f}));
        Material set;
        material->Apply(set);
        EXPECT_EQ(set.metallic, 0.5f);
        EXPECT_EQ(set.normalScale, 4.0f);

        MaterialAsset asset = material->GetAsset();
        eastl::erase_if(asset.textures, [](const MaterialTexture& texture) { return texture.name == "normalMap"_intern; });
        asset.parameters = {ValueOf("roughnessFactor"_intern, 0.25f)};
        material->Reload(std::move(asset));
        Material reloaded;
        material->Apply(reloaded);
        EXPECT_EQ(Packed(reloaded.tint), Packed(Color{255, 255, 255, 255}));
        EXPECT_EQ(reloaded.roughness, 0.25f);
        EXPECT_EQ(reloaded.normalScale, 1.0f);
        EXPECT_TRUE(reloaded.texture);
        EXPECT_FALSE(reloaded.normalMap);
    }

    TEST_F(MaterialResourceTest, ApplyTakesTheMapsOfAReplacedShader) {
        ReplaceShader("MaterialFollowMaps", {}, {"foam"});
        MaterialAsset asset;
        asset.shader = "MaterialFollowMaps"_intern;
        asset.textures = {PictureOf("foam"_intern, "evictprobe/MaterialFoam.evictprobe"_intern), PictureOf("baseColor"_intern, "evictprobe/MaterialBase.evictprobe"_intern)};
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("maps.material.xml"_intern, asset);
        Material before;
        material->Apply(before);
        ASSERT_FALSE(before.texture);

        // The new order moves the picture that was there
        ReplaceShader("MaterialFollowMaps", {}, {"baseColor", "foam"});
        Material after;
        material->Apply(after);
        ASSERT_TRUE(after.texture);
        EXPECT_EQ(after.texture.Get(), material->FindTexture("baseColor"_intern));
    }

    TEST_F(MaterialResourceTest, ADroppedMaterialFollowsNothing) {
        ReplaceShader("MaterialFollowDropped", {"speed"});
        MaterialAsset asset;
        asset.shader = "MaterialFollowDropped"_intern;
        asset.parameters = {ValueOf("speed"_intern, 4.0f)};
        IntrusivePtr<MaterialResource> material = MaterialResource::Create("dropped.material.xml"_intern, asset);
        material->Prepare();
        material.Reset();
        LogRecorder log;

        ReplaceShader("MaterialFollowDropped", {"other"});
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"dropped.material.xml"}), 0u);
    }

    TEST_F(MaterialResourceTest, ValueWritesSayNoFindingAndNoMissingShaderAgain) {
        LogRecorder log;
        MaterialAsset lit;
        lit.parameters = {ValueOf("noSuchValue"_intern, 1.0f), ValueOf("normalScale"_intern, 1.0f)};
        MaterialAsset lost;
        lost.shader = "NoLayerHasTheReloaded"_intern;
        const IntrusivePtr<MaterialResource> known = MaterialResource::Create("known.material.xml"_intern, lit);
        const IntrusivePtr<MaterialResource> gone = MaterialResource::Create("gone.material.xml"_intern, lost);
        known->Prepare();
        gone->Prepare();

        lit.parameters[1].x = 2.0f;
        known->Reload(lit);
        lost.parameters.push_back(ValueOf("speed"_intern, 2.0f));
        lost.textures.push_back(PictureOf("baseColor"_intern, "evictprobe/MaterialBase.evictprobe"_intern));
        gone->Reload(lost);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"noSuchValue"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoLayerHasTheReloaded"}), 1u);
        EXPECT_NE(gone->FindTexture("baseColor"_intern), nullptr);
    }

    TEST_F(MaterialResourceTest, AFailedMaterialBecomesLoadedForWhoeverHoldsIt) {
        const IntrusivePtr<MaterialResource> material = Load("broken.material.xml", R"(<Material colour="red"/>)");
        ASSERT_EQ(material->GetState(), ResourceState::Failed);

        material->Reload({});
        Material surface;
        material->Apply(surface);

        EXPECT_EQ(material->GetState(), ResourceState::Loaded);
        EXPECT_EQ(surface.asset, material.Get());
    }

    TEST_F(MaterialResourceTest, AnAssetForAMaterialNobodyDrewAsksForNothing) {
        LogRecorder log;
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("idle.material.xml"_intern, {});
        MaterialAsset asset;
        asset.shader = "NoLayerHasTheIdleOne"_intern;
        material->Reload(asset);
        LogEvent::Flush();

        EXPECT_EQ(material->GetAsset().shader, "NoLayerHasTheIdleOne"_intern);
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoLayerHasTheIdleOne"}), 0u);
    }

}  // namespace BECore::Tests
