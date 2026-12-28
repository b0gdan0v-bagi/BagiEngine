#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Gpu2DMaterialCases.h>
#include <Common/GpuMaterialCases.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScopedContentMount.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const ShaderId kSpriteShader = PoolString::Intern(Gpu2DMaterial::kShader);

        IntrusivePtr<MaterialResource> MakeMaterial(PoolString path, StringView shader) {
            MaterialAsset asset;
            asset.shader = PoolString::Intern(shader);
            return MaterialResource::Create(path, asset);
        }

    }  // namespace

    class SpriteMaterialShaderTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            BAGI_SKIP_WITHOUT_SHADER_TOOLS();
            _layer = MakeUnique<GpuGameShader::GameShaderLayer>(Gpu2DMaterial::kShader, Gpu2DMaterial::kDescriptor, Gpu2DMaterial::kSource);
            ASSERT_TRUE(_layer->mounted);
        }

        UniquePtr<GpuGameShader::GameShaderLayer> _layer;
    };

    TEST_F(SpriteMaterialShaderTest, AShaderOverTheSpriteIncludeFitsTheSpritePipeline) {
        const ShaderReflection& declared = Require(CoreManager::GetShaderLibrary().Resolve(kSpriteShader)).reflection;
        const PipelineDesc desc = GpuPainter2D::MakeSpritePipelineDesc(kSpriteShader, BlendMode::Alpha, declared.drawConstantsSize);

        const GpuValidation described = ValidatePipelineDesc(desc);
        EXPECT_TRUE(described) << (described ? "" : described.error().c_str());
        const GpuValidation fits = ValidatePipelineShader(desc, declared.ToInterface());
        EXPECT_TRUE(fits) << (fits ? "" : fits.error().c_str());
        // Every input of the sprite vertex, and the drawn picture in slot 0 before the shader's own
        EXPECT_EQ(declared.vertexLocations, (Vector<uint32_t>{kDraw2DPositionLocation, kDraw2DColorLocation, kDraw2DUvLocation, kSprite2DBoundsLocation, kSprite2DValuesLocation}));
        EXPECT_EQ(declared.textureNames, (Vector<String>{"sprite", "pattern"}));
    }

    TEST_F(SpriteMaterialShaderTest, OnlyAMaterialOfASpriteShaderDrawsASpriteAndAnotherSaysSoOnce) {
        _layer->WriteShaderFile("GameFlat.shader", GpuMaterial::kDescriptor);
        _layer->WriteShaderFile("GameFlat.slang", GpuMaterial::kSource);
        _layer->WriteShaderFile("GameTorn.shader", R"(<Shader source="GameTorn.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)");
        _layer->WriteShaderFile("GameTorn.slang", "#include \"Sprite2D.slangh\"\nfloat4 fsMain(");
        CoreManager::GetShaderLibrary().Refresh();
        const TestTempFolder folder("SpriteMaterial");
        const ScopedContentMount mount(folder.Root());
        const String path = folder.Write("sprite.material.xml", String(Gpu2DMaterial::kMaterial));
        ResourceManager& resources = CoreManager::GetResourceManager();
        const IntrusivePtr<MaterialResource> sprite = resources.Load<MaterialResource>(path.c_str()).GetPtr();
        const Array<IntrusivePtr<MaterialResource>, 4> others{MakeMaterial("lit.material.xml"_intern, ""), MakeMaterial("surface.material.xml"_intern, "GameFlat"),
                                                              MakeMaterial("lost.material.xml"_intern, "NoLayerHasThis"), MakeMaterial("torn.material.xml"_intern, "GameTorn")};

        LogRecorder log;
        for (int draw = 0; draw < 2; ++draw) {
            EXPECT_TRUE(sprite->PrepareForSprite());
            for (const IntrusivePtr<MaterialResource>& other : others) {
                EXPECT_FALSE(other->PrepareForSprite()) << String(other->GetPath().ToStringView()).c_str();
            }
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"sprite.material.xml", "no sprite shader"}), 0u);
        for (const IntrusivePtr<MaterialResource>& other : others) {
            EXPECT_EQ(log.Count(LogLevel::Warning, {other->GetPath().ToStringView(), "no sprite shader"}), 1u) << String(other->GetPath().ToStringView()).c_str();
        }
        resources.Evict(path.c_str());
    }

    TEST_F(SpriteMaterialShaderTest, TheAnswerFollowsAReloadAndAReplacedShader) {
        ShaderLibrary& library = CoreManager::GetShaderLibrary();
        const IntrusivePtr<MaterialResource> material = MakeMaterial("changing.material.xml"_intern, "");
        EXPECT_FALSE(material->PrepareForSprite());

        MaterialAsset asset = material->GetAsset();
        asset.shader = kSpriteShader;
        material->Reload(asset);
        EXPECT_TRUE(material->PrepareForSprite());

        const CompiledShader fitting = Require(library.Find(kSpriteShader));
        CompiledShader reframed = fitting;
        reframed.reflection.frameConstantsSize += kConstantsAlignment;
        library.Replace(std::move(reframed));
        EXPECT_FALSE(material->PrepareForSprite());

        library.Replace(fitting);
        EXPECT_TRUE(material->PrepareForSprite());
    }

}  // namespace BECore::Tests
