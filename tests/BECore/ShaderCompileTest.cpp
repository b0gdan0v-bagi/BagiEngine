#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Renderer/Shader/ShaderForms.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/Renderer/Shader/ShaderToolRun.h>
#include <BECore/ShaderTestSupport.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSpirvMagic = 0x07230203;
        constexpr uint32_t kSpirv10 = 0x00010000;
        constexpr uint32_t kSpirv13 = 0x00010300;

        uint32_t Word(const Vector<uint8_t>& code, size_t index) {
            if (code.size() < (index + 1) * sizeof(uint32_t)) {
                return 0;
            }
            uint32_t word = 0;
            std::memcpy(&word, code.data() + index * sizeof(uint32_t), sizeof(word));
            return word;
        }

        String Text(const Vector<uint8_t>& code) {
            return String(reinterpret_cast<const char*>(code.data()), code.size());
        }

        size_t CountFiles(const String& folder) {
            size_t count = 0;
            [[maybe_unused]] const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView, FileKind) {
                ++count;
                return true;
            });
            return count;
        }

        const Vector<uint8_t>& Blob(const ShaderBlobs& blobs, ShaderForm form, ShaderStage stage) {
            return Require(blobs.Find(form, stage));
        }

    }  // namespace

    TEST(ShaderCompileTest, Draw2DIsCompiledIntoEveryFormAndStage) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        const auto compiled = CompileShaderForms(MakeEngineShaderRequest(ShippedDescriptor("Draw2D"), work.PathOf(".")));
        const ShaderBlobs& blobs = Require(compiled);

        for (const ShaderStage stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
            EXPECT_EQ(Word(Blob(blobs, ShaderForm::VulkanSpirv, stage), 0), kSpirvMagic);
            EXPECT_EQ(Word(Blob(blobs, ShaderForm::VulkanSpirv, stage), 1), kSpirv13);
            EXPECT_EQ(Word(Blob(blobs, ShaderForm::SdlSpirv, stage), 0), kSpirvMagic);
            EXPECT_EQ(Word(Blob(blobs, ShaderForm::SdlSpirv, stage), 1), kSpirv10);
        }
        const String metalVertex = Text(Blob(blobs, ShaderForm::Metal, ShaderStage::Vertex));
        const String metalFragment = Text(Blob(blobs, ShaderForm::Metal, ShaderStage::Fragment));
        EXPECT_NE(metalVertex.find("vsMain"), String::npos);
        EXPECT_NE(metalFragment.find("fsMain"), String::npos);

        const String glslVertex = Text(Blob(blobs, ShaderForm::GlslEs, ShaderStage::Vertex));
        const String glslFragment = Text(Blob(blobs, ShaderForm::GlslEs, ShaderStage::Fragment));
        EXPECT_EQ(glslVertex.rfind("#version 300 es", 0), 0u) << glslVertex.c_str();
        EXPECT_EQ(glslFragment.rfind("#version 300 es", 0), 0u);
        // The interface of the two stages meets by these names
        EXPECT_NE(glslVertex.find("bagiVarying0"), String::npos);
        EXPECT_NE(glslFragment.find("bagiVarying0"), String::npos);

        const String wgslVertex = Text(Blob(blobs, ShaderForm::Wgsl, ShaderStage::Vertex));
        const String wgslFragment = Text(Blob(blobs, ShaderForm::Wgsl, ShaderStage::Fragment));
        EXPECT_NE(wgslVertex.find("fn vsMain"), String::npos) << wgslVertex.c_str();
        EXPECT_NE(wgslFragment.find("fn fsMain"), String::npos) << wgslFragment.c_str();
    }

    // Sprite2D.slangh has semantics whose indices are not its locations, which slangc alone numbers the WGSL inputs by
    TEST(ShaderCompileTest, TheWgslFormReadsItsVerticesAtTheLocationsOfTheOtherForms) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        ShaderCompileRequest request = MakeEngineShaderRequest(ShippedDescriptor("SpriteFlash"), work.PathOf("."));
        request.forms = {ShaderForm::Wgsl};
        const auto compiled = CompileShader("SpriteFlash", request);
        const CompiledShader& shader = Require(compiled);

        const String wgsl = Text(Blob(shader.blobs, ShaderForm::Wgsl, ShaderStage::Vertex));
        const size_t inputs = wgsl.find("struct vertexInput");
        ASSERT_NE(inputs, String::npos) << wgsl.c_str();
        const String members = wgsl.substr(inputs, wgsl.find('}', inputs) - inputs);
        // By the name the source gives the input, which slangc keeps with a number behind it
        const Array<Pair<StringView, uint32_t>, 5> expected{{{"position_", 0}, {"color_", 1}, {"uv_", 2}, {"bounds_", 3}, {"values_", 4}}};
        for (const auto& [name, location] : expected) {
            const String declared = Format("@location({}) {}", location, name);
            EXPECT_NE(members.find(declared), String::npos) << declared.c_str() << " in " << members.c_str();
        }
    }

    TEST(ShaderCompileTest, SdlSpirvTakesTheBindingLayoutOfItsStage) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        // SDL fixes the sets of each stage, so the stage define must change the code against the default layout
        const TestTempFolder work("ShaderCompileTest");
        ShaderCompileRequest request = MakeEngineShaderRequest(ShippedDescriptor("Draw2D"), work.PathOf("."));
        request.forms = {ShaderForm::VulkanSpirv, ShaderForm::SdlSpirv};
        const auto compiled = CompileShaderForms(request);
        const ShaderBlobs& blobs = Require(compiled);
        EXPECT_NE(Blob(blobs, ShaderForm::VulkanSpirv, ShaderStage::Vertex), Blob(blobs, ShaderForm::SdlSpirv, ShaderStage::Vertex));
        EXPECT_NE(Blob(blobs, ShaderForm::VulkanSpirv, ShaderStage::Fragment), Blob(blobs, ShaderForm::SdlSpirv, ShaderStage::Fragment));
    }

    TEST(ShaderCompileTest, WebGlDefinesReachTheGlslFormOnly) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        const String rowTexels = Format("BAGI_STORAGE_ROW_TEXELS={}", ShaderFormArguments::kWebGlStorageRowTexels);
        ShaderCompileRequest request =
            MakeEngineShaderRequest(MakeDescriptor("Lit3D.slang", "vsMain", "fsMain", {"SKINNED", "SURFACE", "INSTANCED"}, {"BAGI_STORAGE_TEXTURE", rowTexels}), work.PathOf("."));
        request.forms = {ShaderForm::VulkanSpirv, ShaderForm::GlslEs, ShaderForm::Wgsl};
        const auto compiled = CompileShaderForms(request);
        const ShaderBlobs& blobs = Require(compiled);

        // The joint matrices are a texture, not a `buffer` block, which ES 3.00 lacks
        const String glsl = Text(Blob(blobs, ShaderForm::GlslEs, ShaderStage::Vertex));
        EXPECT_NE(glsl.find("jointColumns"), String::npos);
        EXPECT_EQ(glsl.find("buffer "), String::npos) << glsl.c_str();
        const String wgsl = Text(Blob(blobs, ShaderForm::Wgsl, ShaderStage::Vertex));
        EXPECT_NE(wgsl.find("var<storage, read> jointColumns"), String::npos) << wgsl.c_str();
        // The Vulkan form reads a storage buffer: a different module
        EXPECT_NE(Blob(blobs, ShaderForm::VulkanSpirv, ShaderStage::Vertex).size(), Blob(blobs, ShaderForm::GlslEs, ShaderStage::Vertex).size());
    }

    TEST(ShaderCompileTest, TheDrawBlockOfTheWgslFormHasTheOffsetsOfTheVulkanForm) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        // Every kind of field the reflection lets stand before a parameter, so the last offset depends on all of them
        const TestTempFolder work("ShaderCompileTest");
        const String source = work.Write("Block.slang", String(R"(#include "ShaderBindings.slangh"

struct DrawConstants {
    float first;
    float second;
    float2 pair;
    float3 triple;
    float3 points[1];
    float4x4 model;
    float last;
};
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

[shader("vertex")]
float4 vsMain() : SV_Position {
    return mul(draw.model, float4(1.0)) + draw.first + draw.second + draw.pair.x + draw.triple.x + draw.points[0].x + draw.last;
}
)"));
        ShaderCompileRequest request = MakeEngineShaderRequest(MakeDescriptor("Block.slang", "vsMain", ""), work.PathOf("."));
        request.sourcePath = source;
        const auto reflected = ReflectShader(request);
        ASSERT_TRUE(reflected.has_value()) << reflected.error().c_str();
        const ShaderReflection& vulkan = *reflected;
        ASSERT_EQ(vulkan.parameters.size(), 5u);

        const String jsonPath = work.PathOf("wgsl.json");
        const auto ran = ShaderToolRun::Run(ShaderToolRun::SlangArguments(request, ShaderForm::Wgsl, ShaderStage::Vertex, "vsMain", work.PathOf("block.wgsl"), jsonPath));
        ASSERT_TRUE(ran.has_value()) << ran.error().c_str();
        const String json = ReadFile(Path(StringView(jsonPath)));
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(json).has_value());
        const auto parameters = JsonView(tape, 0).Find("parameters");
        Optional<JsonView> fields;
        for (const JsonView parameter : Require(parameters).Items()) {
            const auto type = parameter.Find("type");
            const auto layout = Require(type).Find("elementVarLayout");
            const auto element = Require(layout).Find("type");
            fields = Require(element).Find("fields");
        }

        size_t matched = 0;
        for (const JsonView field : Require(fields).Items()) {
            const auto name = field.Find("name");
            const auto binding = field.Find("binding");
            const auto offset = Require(binding).Find("offset");
            for (const ShaderParameter& parameter : vulkan.parameters) {
                if (Require(name).TextEquals(parameter.name)) {
                    EXPECT_EQ(Require(offset).AsInt64().value_or(-1), parameter.offset) << parameter.name.c_str();
                    ++matched;
                }
            }
        }
        EXPECT_EQ(matched, vulkan.parameters.size());
    }

    TEST(ShaderCompileTest, AShaderWithoutAFragmentEntryHasNoFragmentBlob) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        const auto compiled = CompileShaderForms(MakeEngineShaderRequest(ShippedDescriptor("ShadowDepth3DInstanced"), work.PathOf(".")));
        const ShaderBlobs& blobs = Require(compiled);
        for (size_t form = 0; form < kShaderFormCount; ++form) {
            EXPECT_TRUE(blobs.Has(static_cast<ShaderForm>(form), ShaderStage::Vertex));
            EXPECT_FALSE(blobs.Has(static_cast<ShaderForm>(form), ShaderStage::Fragment));
        }
    }

    TEST(ShaderCompileTest, ASyntaxErrorNamesTheFormAndStageAndLeavesNothingBehind) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        const String source = work.Write("Broken.slang", String("float4 vsMain( : SV_Position { return 1 }\n"));
        ShaderCompileRequest request;
        request.descriptor = MakeDescriptor("Broken.slang", "vsMain", "");
        request.sourcePath = source;
        request.tools = *TestShaderTools();
        const TestTempFolder output("ShaderCompileOutput");
        request.workFolder = output.PathOf(".");

        const auto compiled = CompileShaderForms(request);
        ASSERT_FALSE(compiled.has_value());
        EXPECT_NE(compiled.error().find("VulkanSpirv"), String::npos) << compiled.error().c_str();
        EXPECT_NE(compiled.error().find("Vertex"), String::npos);
        EXPECT_NE(compiled.error().find("Broken.slang"), String::npos);
        EXPECT_EQ(CountFiles(output.PathOf(".")), 0u);
    }

    TEST(ShaderCompileTest, ASuccessfulCompileLeavesNothingBehindEither) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        const auto compiled = CompileShaderForms(MakeEngineShaderRequest(ShippedDescriptor("ShadowDepth3DInstanced"), work.PathOf(".")));
        EXPECT_TRUE(compiled.has_value());
        EXPECT_EQ(CountFiles(work.PathOf(".")), 0u);
    }

    TEST(ShaderCompileTest, AnUnusableDescriptorIsRefusedBeforeAnyToolRuns) {
        ShaderCompileRequest request;
        request.descriptor = MakeDescriptor("../Escape.slang", "vsMain", "");
        request.sourcePath = "Escape.slang";
        request.tools.slangc = "slangc-that-does-not-exist";
        request.workFolder = "work";
        const auto compiled = CompileShaderForms(request);
        ASSERT_FALSE(compiled.has_value());
        EXPECT_NE(compiled.error().find("not usable"), String::npos) << compiled.error().c_str();
    }

}  // namespace BECore::Tests
