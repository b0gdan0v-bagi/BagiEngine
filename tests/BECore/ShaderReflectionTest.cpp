#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Require.h>
#include <Common/TempPath.h>

namespace BECore::Tests {

    namespace {

        /// The shaders of `ShaderIds`, each a descriptor of `config/shaders`
        Vector<ShaderId> BuildShaders() {
            return {ShaderIds::draw2D,
                    ShaderIds::lit3D,
                    ShaderIds::lit3DShadowed,
                    ShaderIds::shadowDepth3D,
                    ShaderIds::lit3DInstanced,
                    ShaderIds::lit3DShadowedInstanced,
                    ShaderIds::shadowDepth3DInstanced,
                    ShaderIds::shadowDepth3DCutoutInstanced,
                    ShaderIds::shadowDepth3DWindInstanced,
                    ShaderIds::lit3DSurfaceInstanced,
                    ShaderIds::lit3DSurfaceShadowedInstanced,
                    ShaderIds::lit3DSurfaceFadeInstanced,
                    ShaderIds::lit3DSurfaceShadowedFadeInstanced,
                    ShaderIds::shadowDepth3DFadeInstanced,
                    ShaderIds::lit3DSkinned,
                    ShaderIds::lit3DSkinnedShadowed,
                    ShaderIds::lit3DSkinnedFade,
                    ShaderIds::lit3DSkinnedShadowedFade,
                    ShaderIds::shadowDepth3DSkinned,
                    ShaderIds::sky,
                    ShaderIds::particle3D,
                    ShaderIds::tonemapAces,
                    ShaderIds::tonemapAgx,
                    ShaderIds::bloomThreshold,
                    ShaderIds::bloomDownsample,
                    ShaderIds::bloomUpsample,
                    ShaderIds::depthOfFieldPrefilter,
                    ShaderIds::depthOfFieldGather,
                    ShaderIds::depthOfFieldFill,
                    ShaderIds::depthOfFieldComposite,
                    ShaderIds::motionBlurTileX,
                    ShaderIds::motionBlurTileY,
                    ShaderIds::motionBlurNeighbors,
                    ShaderIds::motionBlurGather,
                    ShaderIds::lit3DReflectInstanced,
                    ShaderIds::screenReflectionCopy,
                    ShaderIds::screenReflectionDownsample,
                    ShaderIds::fxaa,
                    ShaderIds::colorGradeLut,
                    ShaderIds::colorGradeVignette,
                    ShaderIds::colorGradeLutVignette,
                    ShaderIds::sceneDepthView,
                    ShaderIds::sceneNormalView,
                    ShaderIds::sceneMotionView,
                    ShaderIds::cameraMotion,
                    ShaderIds::temporalResolve,
                    ShaderIds::temporalSharpen,
                    ShaderIds::objectMotion,
                    ShaderIds::objectMotionSkinned,
                    ShaderIds::objectMotionWind,
                    ShaderIds::motionReactive,
                    ShaderIds::motionReactiveSkinned,
                    ShaderIds::motionReactiveBillboard,
                    ShaderIds::upscale,
                    ShaderIds::ambientOcclusion,
                    ShaderIds::ambientOcclusionBlur,
                    ShaderIds::decal3D,
                    ShaderIds::decal3DShadowed};
        }

        void ExpectSameInterface(const ShaderInterface& expected, const ShaderInterface& actual, const char* name) {
            EXPECT_EQ(actual.frameConstantsSize, expected.frameConstantsSize) << name;
            EXPECT_EQ(actual.drawConstantsSize, expected.drawConstantsSize) << name;
            EXPECT_EQ(actual.textureSlots, expected.textureSlots) << name;
            EXPECT_EQ(actual.screenTexture, expected.screenTexture) << name;
            EXPECT_EQ(actual.fragmentStage, expected.fragmentStage) << name;
            EXPECT_EQ(actual.storageStride, expected.storageStride) << name;
            ASSERT_EQ(actual.vertexLocations.size(), expected.vertexLocations.size()) << name;
            for (size_t i = 0; i < expected.vertexLocations.size(); ++i) {
                EXPECT_EQ(actual.vertexLocations[i], expected.vertexLocations[i]) << name << " location " << i;
            }
        }

        // A vertex entry with a 64-byte frame block, a push constant block, two inputs and a structured buffer of 16-byte elements
        constexpr StringView kGoodVertex =
            R"({"version":"1.1","parameters":[)"
            R"({"name":"frame","binding":{"kind":"descriptorTableSlot","index":0},"type":{"kind":"constantBuffer","elementVarLayout":{"binding":{"kind":"uniform","offset":0,"size":64}}}},)"
            R"({"name":"draw","binding":{"kind":"pushConstantBuffer","index":0},"type":{"kind":"constantBuffer","elementVarLayout":{"type":{"kind":"struct","fields":[]},"binding":{"kind":"uniform","offset":0,"size":80}}}},)"
            R"({"name":"joints","binding":{"kind":"descriptorTableSlot","index":1},"type":{"kind":"resource","baseShape":"structuredBuffer","resultType":{"kind":"vector","sizes":[{"kind":"uniform","value":12,"alignment":16}]}}},)"
            R"({"name":"image","binding":{"kind":"descriptorTableSlot","space":1,"index":0},"type":{"kind":"resource","baseShape":"texture2D"}}],)"
            R"("entryPoints":[{"name":"vsMain","stage":"vertex","parameters":[{"name":"input","binding":{"kind":"varyingInput","index":0,"count":3},"type":{"kind":"struct","fields":[)"
            R"({"name":"position","type":{"kind":"vector"},"binding":{"kind":"varyingInput","index":0}},)"
            R"({"name":"model","type":{"kind":"matrix"},"binding":{"kind":"varyingInput","index":4,"count":2}},)"
            R"({"name":"id","type":{"kind":"scalar"}}]}}],)"
            R"("bindings":[{"name":"frame","binding":{"kind":"descriptorTableSlot","index":0,"used":1}},{"name":"draw","binding":{"kind":"pushConstantBuffer","index":0}},)"
            R"({"name":"joints","binding":{"kind":"descriptorTableSlot","index":1,"used":1}},{"name":"image","binding":{"kind":"descriptorTableSlot","space":1,"index":0,"used":0}}]}]})";

        // A fragment entry that reads the textures in slots 0 and 1
        constexpr StringView kGoodFragment =
            R"({"version":"1.1","parameters":[)"
            R"({"name":"image","binding":{"kind":"descriptorTableSlot","space":1,"index":0},"type":{"kind":"resource","baseShape":"texture2D"}},)"
            R"({"name":"shadow","binding":{"kind":"descriptorTableSlot","space":2,"index":0},"type":{"kind":"resource","baseShape":"texture2D"}},)"
            R"({"name":"unused","binding":{"kind":"descriptorTableSlot","space":3,"index":0},"type":{"kind":"resource","baseShape":"texture2D"}}],)"
            R"("entryPoints":[{"name":"fsMain","stage":"fragment","bindings":[)"
            R"({"name":"image","binding":{"kind":"descriptorTableSlot","space":1,"index":0,"used":1}},{"name":"shadow","binding":{"kind":"descriptorTableSlot","space":2,"index":0,"used":1}},)"
            R"({"name":"unused","binding":{"kind":"descriptorTableSlot","space":3,"index":0,"used":0}}]}]})";

        /// A vertex entry whose push constant block holds @p fields, a block of @p size bytes
        String DrawBlockDocument(uint32_t size, StringView fields) {
            return Format(R"({{"parameters":[{{"name":"draw","binding":{{"kind":"pushConstantBuffer","index":0}},"type":{{"kind":"constantBuffer","elementVarLayout":{{)"
                          R"("type":{{"kind":"struct","fields":[{}]}},"binding":{{"kind":"uniform","offset":0,"size":{}}}}}}}}}],)"
                          R"("entryPoints":[{{"name":"vsMain","stage":"vertex"}}]}})",
                          fields, size);
        }

        String Field(StringView name, StringView type, uint32_t offset) {
            return Format(R"({{"name":"{}","type":{},"binding":{{"kind":"uniform","offset":{}}}}})", name, type, offset);
        }

        constexpr StringView kFloat = R"({"kind":"scalar","scalarType":"float32"})";
        constexpr StringView kInt = R"({"kind":"scalar","scalarType":"int32"})";
        constexpr StringView kFloat2 = R"({"kind":"vector","elementCount":2,"elementType":{"kind":"scalar","scalarType":"float32"}})";
        constexpr StringView kFloat3 = R"({"kind":"vector","elementCount":3,"elementType":{"kind":"scalar","scalarType":"float32"}})";
        constexpr StringView kFloat4 = R"({"kind":"vector","elementCount":4,"elementType":{"kind":"scalar","scalarType":"float32"}})";
        constexpr StringView kFloat4x4 = R"({"kind":"matrix","rowCount":4,"columnCount":4,"elementType":{"kind":"scalar","scalarType":"float32"}})";
        constexpr StringView kFloatArray = R"({"kind":"array","elementCount":2,"elementType":{"kind":"scalar","scalarType":"float32"}})";

        String Fields(std::initializer_list<String> fields) {
            String text;
            for (const String& field : fields) {
                if (!text.empty()) {
                    text += ",";
                }
                text += field;
            }
            return text;
        }

        String Replaced(StringView text, StringView from, StringView to) {
            String result(text);
            const size_t at = result.find(from.data(), 0, from.size());
            EXPECT_NE(at, String::npos) << String(from).c_str();
            if (at != String::npos) {
                result.replace(at, from.size(), String(to));
            }
            return result;
        }

        /// The refusal message, or an empty text when the documents were accepted
        String RefusalOf(StringView vertex, Optional<StringView> fragment) {
            const auto parsed = ParseShaderReflection(vertex, fragment);
            return parsed ? String() : parsed.error();
        }

    }  // namespace

    TEST(ShaderReflectionTest, EveryShippedShaderReflectsAndTheLibraryGivesThatInterface) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        EngineEnvironment::EnsureCoreServices();
        const TestTempFolder work("ShaderReflectionTest");
        for (const ShaderId id : BuildShaders()) {
            const auto reflected = ReflectShader(MakeEngineShaderRequest(ShippedDescriptor(id.ToStringView()), work.PathOf(".")));
            ASSERT_TRUE(reflected.has_value()) << id.CStr() << ": " << reflected.error().c_str();
            const Optional<ShaderInterface> fromLibrary = FindShaderInterface(id);
            ASSERT_TRUE(fromLibrary.has_value()) << id.CStr();
            ExpectSameInterface(reflected->ToInterface(), *fromLibrary, id.CStr());
        }
    }

    TEST(ShaderReflectionTest, TheStorageRowOfTheShippedSkinnedShadersIsTheOneTheWebGlDeviceFills) {
        const String expected = Format("BAGI_STORAGE_ROW_TEXELS={}", ShaderFormArguments::kWebGlStorageRowTexels);
        for (const ShaderId id : Vector<ShaderId>{ShaderIds::lit3DSkinned, ShaderIds::lit3DSkinnedShadowed, ShaderIds::shadowDepth3DSkinned}) {
            const ShaderDescriptor descriptor = ShippedDescriptor(id.ToStringView());
            ASSERT_EQ(descriptor.webGlDefines.size(), 2u) << id.CStr();
            EXPECT_EQ(descriptor.webGlDefines[0], "BAGI_STORAGE_TEXTURE") << id.CStr();
            EXPECT_EQ(descriptor.webGlDefines[1], expected) << id.CStr();
        }
    }

    TEST(ShaderReflectionTest, ReflectionLeavesNothingInTheWorkFolder) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderReflectionTest");
        const auto reflected = ReflectShader(MakeEngineShaderRequest(ShippedDescriptor("Draw2D"), work.PathOf(".")));
        ASSERT_TRUE(reflected.has_value());
        size_t files = 0;
        [[maybe_unused]] const auto walked = WalkDirectory(work.PathOf("."), WalkMode::Folder, [&](StringView, FileKind) {
            ++files;
            return true;
        });
        EXPECT_EQ(files, 0u);
    }

    TEST(ShaderReflectionTest, ADepthOnlyShaderHasNoFragmentStageAndNoTexture) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderReflectionTest");
        const auto reflected = ReflectShader(MakeEngineShaderRequest(ShippedDescriptor("ShadowDepth3D"), work.PathOf(".")));
        const ShaderReflection& shader = Require(reflected);
        EXPECT_FALSE(shader.fragmentStage);
        EXPECT_EQ(shader.textureSlots, 0u);
    }

    TEST(ShaderReflectionTest, ATextureOnlyTheVertexStageDeclaresIsNotASlot) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        // Lit3D declares its base colour for both stages and reads it in the fragment stage alone: the slot count is the fragment's
        const TestTempFolder work("ShaderReflectionTest");
        const auto reflected = ReflectShader(MakeEngineShaderRequest(ShippedDescriptor("Lit3D"), work.PathOf(".")));
        EXPECT_EQ(Require(reflected).textureSlots, 1u);
    }

    TEST(ShaderReflectionTest, AScreenTextureTakesTheSlotAfterTheNumberedOnes) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderReflectionTest");
        const String source = work.Write("Screen.slang", R"(#include "ShaderBindings.slangh"
BAGI_TEXTURE(0) Sampler2D baseColor;
BAGI_SCREEN_TEXTURE(1) Sampler2D behind;
[shader("vertex")]
float4 vsMain() : SV_Position { return float4(0.0, 0.0, 0.0, 1.0); }
[shader("fragment")]
float4 fsMain() : SV_Target { return baseColor.Sample(float2(0.5, 0.5)) + behind.Sample(float2(0.5, 0.5)); }
)");
        ShaderCompileRequest request = MakeEngineShaderRequest(MakeDescriptor("Screen.slang", "vsMain", "fsMain"), work.PathOf("."));
        request.sourcePath = source;
        const auto reflected = ReflectShader(request);
        ASSERT_TRUE(reflected.has_value()) << reflected.error().c_str();
        EXPECT_EQ(reflected->textureNames, (Vector<String>{"baseColor", "behind"}));
        EXPECT_EQ(reflected->textureSlots, 2u);
        EXPECT_TRUE(reflected->screenTexture);
    }

    TEST(ShaderReflectionTest, CompileShaderGivesTheNameTheInterfaceAndTheCode) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderReflectionTest");
        const auto compiled = CompileShader("Draw2D", MakeEngineShaderRequest(ShippedDescriptor("Draw2D"), work.PathOf(".")));
        const CompiledShader& shader = Require(compiled);
        EXPECT_EQ(shader.name, "Draw2D");
        const auto reflected = ReflectShader(MakeEngineShaderRequest(ShippedDescriptor("Draw2D"), work.PathOf(".")));
        ExpectSameInterface(Require(reflected).ToInterface(), shader.reflection.ToInterface(), "Draw2D");
        EXPECT_TRUE(shader.blobs.Has(ShaderForm::Metal, ShaderStage::Fragment));
    }

    TEST(ShaderReflectionTest, AReflectedSyntaxErrorNamesTheStageAndTheFile) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderReflectionTest");
        const String source = work.Write("Broken.slang", "this is not slang {");
        ShaderCompileRequest request = MakeEngineShaderRequest(ShippedDescriptor("Draw2D"), work.PathOf("."));
        request.sourcePath = source;
        const auto reflected = ReflectShader(request);
        ASSERT_FALSE(reflected.has_value());
        EXPECT_NE(reflected.error().find("Vertex stage of Broken.slang"), String::npos) << reflected.error().c_str();
    }

    TEST(ShaderReflectionParseTest, ReadsEveryFieldOfAGoodDocument) {
        const auto parsed = ParseShaderReflection(kGoodVertex, kGoodFragment);
        const ShaderReflection& shader = Require(parsed);
        EXPECT_EQ(shader.frameConstantsSize, 64u);
        EXPECT_EQ(shader.drawConstantsSize, 80u);
        // The struct is walked field by field; a field with a count takes that many locations and one with no varyingInput binding none
        EXPECT_EQ(shader.vertexLocations, (Vector<uint32_t>{0, 4, 5}));
        // The element is 12 bytes of a type that aligns to 16
        EXPECT_EQ(shader.storageStride, 16u);
        EXPECT_TRUE(shader.fragmentStage);
        EXPECT_EQ(shader.textureSlots, 2u);
    }

    TEST(ShaderReflectionParseTest, NoFragmentDocumentIsNoFragmentStage) {
        const auto parsed = ParseShaderReflection(kGoodVertex, std::nullopt);
        const ShaderReflection& shader = Require(parsed);
        EXPECT_FALSE(shader.fragmentStage);
        EXPECT_EQ(shader.textureSlots, 0u);
    }

    TEST(ShaderReflectionParseTest, TheFloatFieldsOfTheDrawBlockAreItsParameters) {
        const String document = DrawBlockDocument(108, Fields({Field("model", kFloat4x4, 0), Field("tint", kFloat4, 64), Field("direction", kFloat3, 80), Field("count", kInt, 92),
                                                               Field("offset", kFloat2, 96), Field("gloss", kFloat, 104)}));
        // A float3 gives its fourth float to the int behind it everywhere but in Metal, so what follows is out of step there
        EXPECT_NE(RefusalOf(document, std::nullopt).find("'offset' is not at the same byte"), String::npos) << RefusalOf(document, std::nullopt).c_str();

        const auto parsed =
            ParseShaderReflection(DrawBlockDocument(120, Fields({Field("model", kFloat4x4, 0), Field("tint", kFloat4, 64), Field("direction", kFloat3, 80), Field("offset", kFloat2, 96),
                                                                 Field("count", kInt, 104), Field("gloss", kFloat, 108), Field("weights", kFloatArray, 112)})),
                                  std::nullopt);
        const ShaderReflection& shader = Require(parsed);
        // The block of 120 bytes is rounded up to what a pipeline may declare
        EXPECT_EQ(shader.drawConstantsSize, 128u);
        EXPECT_EQ(shader.parameters, (Vector<ShaderParameter>{{.name = "tint", .offset = 64, .components = 4},
                                                              {.name = "direction", .offset = 80, .components = 3},
                                                              {.name = "offset", .offset = 96, .components = 2},
                                                              {.name = "gloss", .offset = 108, .components = 1}}));
    }

    TEST(ShaderReflectionParseTest, AFloatBehindAnArrayOfFloatsIsRefused) {
        const String refusal = RefusalOf(DrawBlockDocument(16, Fields({Field("weights", kFloatArray, 0), Field("gloss", kFloat, 8)})), std::nullopt);
        EXPECT_NE(refusal.find("'gloss' is not at the same byte"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, ADrawBlockOverTheLimitIsRefused) {
        const String refusal = RefusalOf(DrawBlockDocument(kMaxDrawConstantsBytes + sizeof(float), Field("gloss", kFloat, 0)), std::nullopt);
        EXPECT_NE(refusal.find("132 bytes"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, TheDescriptorGivesParametersTheirDefaults) {
        ShaderReflection reflection;
        reflection.parameters = {{.name = "tint", .offset = 0, .components = 4}, {.name = "gloss", .offset = 16, .components = 1}};
        ShaderParameterDescriptor value;
        value.name = "tint";
        value.x = 0.5f;
        value.color = true;
        ASSERT_TRUE(ApplyShaderParameters({&value, 1}, reflection).has_value());
        EXPECT_EQ(reflection.parameters[0].defaultValue[0], 0.5f);
        EXPECT_TRUE(reflection.parameters[0].color);

        value.name = "gloss";
        const auto colourScalar = ApplyShaderParameters({&value, 1}, reflection);
        ASSERT_FALSE(colourScalar.has_value());
        EXPECT_NE(colourScalar.error().find("'gloss' is marked as a colour"), String::npos);

        value.name = "shine";
        const auto unknown = ApplyShaderParameters({&value, 1}, reflection);
        ASSERT_FALSE(unknown.has_value());
        EXPECT_NE(unknown.error().find("'shine'"), String::npos);
    }

    TEST(ShaderReflectionTest, ACompiledShaderSaysWhatAMaterialCanSet) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderReflectionTest");
        const String source = work.Write("Surface.slang", SurfaceSource());
        ShaderDescriptor descriptor = MakeDescriptor("Surface.slang", "vsMain", "fsMain");
        ShaderParameterDescriptor tint;
        tint.name = "tint";
        tint.x = 1.0f;
        tint.color = true;
        descriptor.parameters.push_back(tint);
        ShaderCompileRequest request = MakeEngineShaderRequest(std::move(descriptor), work.PathOf("."));
        request.sourcePath = source;

        const auto reflected = ReflectShader(request);
        ASSERT_TRUE(reflected.has_value()) << reflected.error().c_str();
        EXPECT_EQ(reflected->textureNames, (Vector<String>{"baseColor", "detail"}));
        EXPECT_EQ(reflected->drawConstantsSize, 48u);
        EXPECT_EQ(reflected->parameters, (Vector<ShaderParameter>{{.name = "tint", .offset = 0, .components = 4, .defaultValue = {1.0f, 0.0f, 0.0f, 1.0f}, .color = true},
                                                                  {.name = "scale", .offset = 16, .components = 2},
                                                                  {.name = "gloss", .offset = 24, .components = 1}}));

        request.descriptor.parameters.back().name = "shine";
        const auto refused = ReflectShader(request);
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("'shine'"), String::npos) << refused.error().c_str();
    }

    TEST(ShaderReflectionParseTest, ADocumentThatIsNotJsonIsRefused) {
        EXPECT_NE(RefusalOf("{\"parameters\": [", std::nullopt).find("vertex"), String::npos);
        EXPECT_FALSE(RefusalOf("", std::nullopt).empty());
    }

    TEST(ShaderReflectionParseTest, AMissingKeyIsRefusedWithItsName) {
        EXPECT_NE(RefusalOf(Replaced(kGoodVertex, "\"parameters\":[{\"name\":\"frame\"", "\"globals\":[{\"name\":\"frame\""), std::nullopt).find("'parameters'"), String::npos);
        EXPECT_NE(RefusalOf(Replaced(kGoodVertex, "\"entryPoints\"", "\"entries\""), std::nullopt).find("'entryPoints'"), String::npos);
        EXPECT_NE(RefusalOf(Replaced(kGoodVertex, "\"stage\":\"vertex\"", "\"phase\":\"vertex\""), std::nullopt).find("'stage'"), String::npos);
        EXPECT_NE(RefusalOf(Replaced(kGoodVertex, "\"size\":64", "\"extent\":64"), std::nullopt).find("'size'"), String::npos);
        EXPECT_NE(RefusalOf(Replaced(kGoodVertex, "\"resultType\"", "\"element\""), std::nullopt).find("'resultType'"), String::npos);
        EXPECT_NE(RefusalOf(Replaced(kGoodVertex, "\"fields\":[]", "\"members\":[]"), std::nullopt).find("'fields'"), String::npos);
    }

    TEST(ShaderReflectionParseTest, ADocumentWithNoEntryPointIsRefused) {
        const String refusal = RefusalOf("{\"parameters\":[],\"entryPoints\":[]}", std::nullopt);
        EXPECT_NE(refusal.find("no entry point"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, AnEntryOfTheOtherStageIsRefused) {
        const String refusal = RefusalOf(kGoodVertex, kGoodVertex);
        EXPECT_NE(refusal.find("fragment entry"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, ATextureOutsideTheEngineLayoutIsRefused) {
        const String space0 = RefusalOf(kGoodVertex, Replaced(kGoodFragment, "\"space\":1,\"index\":0},\"type\"", "\"space\":0,\"index\":0},\"type\""));
        EXPECT_NE(space0.find("BAGI_TEXTURE"), String::npos) << space0.c_str();
        const String cube = RefusalOf(kGoodVertex, Replaced(kGoodFragment, "\"baseShape\":\"texture2D\"", "\"baseShape\":\"textureCube\""));
        EXPECT_NE(cube.find("'image' is not a texture2D"), String::npos) << cube.c_str();
    }

    TEST(ShaderReflectionParseTest, ATextureInTheFrameSetsScreenBindingIsTheLastSlot) {
        const String screen = Replaced(Replaced(kGoodFragment, "\"space\":3,\"index\":0}", "\"index\":2}"), "\"space\":3,\"index\":0,\"used\":0", "\"index\":2,\"used\":1");
        const auto parsed = ParseShaderReflection(kGoodVertex, screen);
        const ShaderReflection& shader = Require(parsed);
        EXPECT_EQ(shader.textureNames, (Vector<String>{"image", "shadow", "unused"}));
        EXPECT_EQ(shader.textureSlots, 3u);
        EXPECT_TRUE(shader.screenTexture);
        EXPECT_EQ(shader.ToInterface().NumberedTextureSlots(), 2u);

        const String two = Replaced(Replaced(screen, "\"space\":2,\"index\":0}", "\"index\":2}"), "\"space\":2,\"index\":0,\"used\":1", "\"index\":2,\"used\":1");
        const String refusal = RefusalOf(kGoodVertex, two);
        EXPECT_NE(refusal.find("'shadow' and 'unused' are both declared with BAGI_SCREEN_TEXTURE"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, AGapInTheTextureSlotsIsRefused) {
        // The fragment entry reads slots 0 and 2
        const String refusal = RefusalOf(kGoodVertex, Replaced(Replaced(kGoodFragment, "\"space\":2,\"index\":0,\"used\":1", "\"space\":2,\"index\":0,\"used\":0"),
                                                               "\"space\":3,\"index\":0,\"used\":0", "\"space\":3,\"index\":0,\"used\":1"));
        EXPECT_NE(refusal.find("gap at slot 1"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, MoreTexturesThanTheEngineHasSlotsIsRefused) {
        const String refusal = RefusalOf(
            kGoodVertex, Replaced(Replaced(kGoodFragment, "\"space\":3,\"index\":0,\"used\":0", "\"space\":3,\"index\":0,\"used\":1"), "\"space\":3,\"index\":0}", "\"space\":8,\"index\":0}"));
        EXPECT_NE(refusal.find("is in slot 7"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, ABindingThatNamesNoParameterIsRefused) {
        const String refusal = RefusalOf(kGoodVertex, Replaced(kGoodFragment, "{\"name\":\"shadow\",\"binding\":{\"kind\":\"descriptorTableSlot\",\"space\":2,\"index\":0,\"used\"",
                                                               "{\"name\":\"ghost\",\"binding\":{\"kind\":\"descriptorTableSlot\",\"space\":2,\"index\":0,\"used\""));
        EXPECT_NE(refusal.find("ghost"), String::npos) << refusal.c_str();
    }

    TEST(ShaderReflectionParseTest, ASizeThatIsNotAnUnsignedIntegerIsRefused) {
        const String refusal = RefusalOf(Replaced(kGoodVertex, "\"size\":64", "\"size\":-4"), std::nullopt);
        EXPECT_NE(refusal.find("'size'"), String::npos) << refusal.c_str();
    }

}  // namespace BECore::Tests
