#include <BECore/File/File.h>
#include <BECore/Format/Format.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Renderer/Shader/ShaderForms.h>
#include <BECore/ShaderTestSupport.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <cstring>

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
        const auto compiled = CompileShaderForms(MakeEngineShaderRequest(MakeDescriptor("Draw2D.slang", "vsMain", "fsMain"), work.PathOf(".")));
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
    }

    TEST(ShaderCompileTest, SdlSpirvTakesTheBindingLayoutOfItsStage) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        // SDL fixes the sets of each stage, so the stage define must change the code against the default layout
        const TestTempFolder work("ShaderCompileTest");
        ShaderCompileRequest request = MakeEngineShaderRequest(MakeDescriptor("Draw2D.slang", "vsMain", "fsMain"), work.PathOf("."));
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
        request.forms = {ShaderForm::VulkanSpirv, ShaderForm::GlslEs};
        const auto compiled = CompileShaderForms(request);
        const ShaderBlobs& blobs = Require(compiled);

        // The joint matrices are a texture, not a `buffer` block, which ES 3.00 lacks
        const String glsl = Text(Blob(blobs, ShaderForm::GlslEs, ShaderStage::Vertex));
        EXPECT_NE(glsl.find("jointColumns"), String::npos);
        EXPECT_EQ(glsl.find("buffer "), String::npos) << glsl.c_str();
        // The Vulkan form reads a storage buffer: a different module
        EXPECT_NE(Blob(blobs, ShaderForm::VulkanSpirv, ShaderStage::Vertex).size(), Blob(blobs, ShaderForm::GlslEs, ShaderStage::Vertex).size());
    }

    TEST(ShaderCompileTest, AShaderWithoutAFragmentEntryHasNoFragmentBlob) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderCompileTest");
        const auto compiled = CompileShaderForms(MakeEngineShaderRequest(MakeDescriptor("ShadowDepth3D.slang", "vsMain", ""), work.PathOf(".")));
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
        const auto compiled = CompileShaderForms(MakeEngineShaderRequest(MakeDescriptor("ShadowDepth3D.slang", "vsMain", ""), work.PathOf(".")));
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
