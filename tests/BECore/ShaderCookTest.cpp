#include <BECore/Cook/ContentCook.h>
#include <BECore/Cook/ContentVerify.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kBadDescriptor = R"(<Shader source="Bad.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)";

        Optional<ShaderToolPaths> NoTools() {
            return std::nullopt;
        }

        bool Contains(const String& text, StringView part) {
            return text.find(part.data(), 0, part.size()) != String::npos;
        }

        /// The first message of the row of @p path in layer @p layer, empty when there is none
        String MessageOf(const CookReport& report, size_t layer, StringView path) {
            const CookRow* row = FindRow(report, layer, path);
            return row != nullptr && !row->messages.empty() ? row->messages.front() : String();
        }

    }  // namespace

    class ShaderCookTest : public ::testing::Test {
    protected:
        CookReport Cook() {
            return CookContent(_tree.Sources(), _tree.Out(), _registry);
        }

        /// The layer 0 of a game with one shader: the descriptor, the source and the include
        void WriteTiny(size_t layer = 0) {
            _tree.Write(layer, "shaders/Tiny.shader", kTinyDescriptor);
            _tree.Write(layer, "shaders/Tiny.slang", TinySource(false));
            WriteTinyBindings(_tree, layer);
        }

        Path CookedShaderFile(size_t layer, StringView name) const {
            return _tree.OutConfig(layer) / "shaders" / name;
        }

        CookTestTree _tree;
        ContentCookRegistry _registry;
    };

    TEST_F(ShaderCookTest, ADescriptorBecomesAShaderbinThatLoadsAndVerifies) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTiny();

        const CookReport report = Cook();
        ASSERT_TRUE(report.Ok()) << report.ToText().c_str();
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Tiny.shader")).outcome, CookOutcome::Cooked);
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Tiny.slang")).outcome, CookOutcome::Skipped);
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/ShaderBindings.slangh")).outcome, CookOutcome::Skipped);
        EXPECT_TRUE(IsFile(CookedShaderFile(0, "Tiny.shaderbin")));
        EXPECT_FALSE(PathExists(CookedShaderFile(0, "Tiny.slang")));
        EXPECT_FALSE(PathExists(CookedShaderFile(0, "Tiny.shader")));
        EXPECT_FALSE(PathExists(_tree.Out() / ".shader-work")) << "the work folder of the tools is removed";

        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);
        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(cooked.Files(), findings);
        EXPECT_TRUE(findings.empty());
        const CompiledShader& tiny = Require(library.Find("Tiny"_intern));
        for (const ShaderForm form : kAllShaderForms) {
            EXPECT_TRUE(tiny.blobs.Has(form, ShaderStage::Vertex)) << EnumUtils<ShaderForm>::ToString(form).data();
            EXPECT_TRUE(tiny.blobs.Has(form, ShaderStage::Fragment)) << EnumUtils<ShaderForm>::ToString(form).data();
        }
        EXPECT_EQ(tiny.reflection.vertexLocations, (Vector<uint32_t>{0}));

        const CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), _registry);
        EXPECT_TRUE(verified.Ok()) << verified.ToText().c_str();
        EXPECT_EQ(Require(FindRow(verified, 0, "shaders/Tiny.shader")).outcome, CookOutcome::Cooked);
        EXPECT_EQ(Require(FindRow(verified, 0, "shaders/Tiny.slang")).outcome, CookOutcome::Skipped);
    }

    TEST_F(ShaderCookTest, TheCookedShaderKeepsTheParametersAndTextureNames) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        _tree.Write(0, "shaders/Surface.shader", R"(<Shader source="Surface.slang" vertexEntry="vsMain" fragmentEntry="fsMain">
  <parameters><item name="gloss" x="0.5"/></parameters>
</Shader>)");
        _tree.Write(0, "shaders/Surface.slang", SurfaceSource());
        WriteTinyBindings(_tree, 0);

        const CookReport report = Cook();
        ASSERT_TRUE(report.Ok()) << report.ToText().c_str();
        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);
        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(cooked.Files(), findings);
        const ShaderReflection& surface = Require(library.Find("Surface"_intern)).reflection;
        EXPECT_EQ(surface.textureNames, (Vector<String>{"baseColor", "detail"}));
        ASSERT_EQ(surface.parameters.size(), 3u);
        EXPECT_EQ(surface.parameters[2], (ShaderParameter{.name = "gloss", .offset = 24, .components = 1, .defaultValue = {0.5f, 0.0f, 0.0f, 1.0f}}));
    }

    TEST_F(ShaderCookTest, TheSameInputsGiveTheSameBytes) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTiny();

        ASSERT_TRUE(Cook().Ok());
        const Vector<uint8_t> first = ReadFileBytes(CookedShaderFile(0, "Tiny.shaderbin"));
        ASSERT_TRUE(Cook().Ok());
        EXPECT_FALSE(first.empty());
        EXPECT_EQ(ReadFileBytes(CookedShaderFile(0, "Tiny.shaderbin")), first);
    }

    TEST_F(ShaderCookTest, ACookThroughTheCacheWritesTheBytesOfACookWithoutIt) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTiny();
        ASSERT_TRUE(Cook().Ok());
        const Vector<uint8_t> uncached = ReadFileBytes(CookedShaderFile(0, "Tiny.shaderbin"));
        ASSERT_FALSE(uncached.empty());

        const Path folder = TestTempDirectory("shadercook");
        {
            ShaderCache cache(folder);
            for (int round = 0; round < 2; ++round) {
                const CookReport report = CookContent(_tree.Sources(), _tree.Out(), _registry, &FindShaderToolPaths, &cache);
                EXPECT_TRUE(report.Ok()) << report.ToText().c_str();
                EXPECT_EQ(ReadFileBytes(CookedShaderFile(0, "Tiny.shaderbin")), uncached) << "round " << round;
            }
            EXPECT_TRUE(cache.HasFolder());
        }
        RemoveDirectory(folder);
    }

    TEST_F(ShaderCookTest, ADescriptorThatDoesNotCompileFailsItsRowAndLeavesNoFile) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTiny();
        _tree.Write(0, "shaders/Bad.shader", kBadDescriptor);
        _tree.Write(0, "shaders/Bad.slang", "this is not slang");

        const CookReport report = Cook();
        EXPECT_FALSE(report.Ok());
        const CookRow& bad = Require(FindRow(report, 0, "shaders/Bad.shader"));
        EXPECT_EQ(bad.outcome, CookOutcome::Failed);
        EXPECT_TRUE(Contains(MessageOf(report, 0, "shaders/Bad.shader"), "VulkanSpirv Vertex stage of Bad.slang")) << MessageOf(report, 0, "shaders/Bad.shader").c_str();
        EXPECT_FALSE(PathExists(CookedShaderFile(0, "Bad.shaderbin")));
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Tiny.shader")).outcome, CookOutcome::Cooked) << "a shader that compiles does not wait for one that does not";
    }

    TEST_F(ShaderCookTest, ADescriptorWithAFindingFailsBeforeAnyTool) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        _tree.Write(0, "shaders/Unknown.shader", R"(<Shader source="Tiny.slang" vertexEntry="vsMain" mystery="1"/>)");
        _tree.Write(0, "shaders/Tiny.slang", TinySource(false));

        const CookReport report = Cook();
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Unknown.shader")).outcome, CookOutcome::Failed);
        EXPECT_FALSE(PathExists(CookedShaderFile(0, "Unknown.shaderbin")));
    }

    TEST_F(ShaderCookTest, ASourceOfAnUpperLayerIncludesWhatALowerLayerHolds) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTinyBindings(_tree, 0);
        _tree.Write(1, "shaders/Tiny.shader", kTinyDescriptor);
        _tree.Write(1, "shaders/Tiny.slang", TinySource(true));

        const CookReport report = Cook();
        ASSERT_TRUE(report.Ok()) << report.ToText().c_str();
        EXPECT_EQ(Require(FindRow(report, 1, "shaders/Tiny.shader")).outcome, CookOutcome::Cooked);
        EXPECT_TRUE(IsFile(CookedShaderFile(1, "Tiny.shaderbin")));
        EXPECT_FALSE(PathExists(CookedShaderFile(0, "Tiny.shaderbin")));

        CookedContent cooked(_tree.Out(), CookTestTree::kLayers);
        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(cooked.Files(), findings);
        EXPECT_EQ(Require(library.Find("Tiny"_intern)).reflection.vertexLocations, (Vector<uint32_t>{0, 1}));
        EXPECT_TRUE(VerifyCooked(_tree.Sources(), _tree.Out(), _registry).Ok());
    }

    TEST_F(ShaderCookTest, WithoutSlangcALayerWithShadersFailsOnceAndOtherLayersCookAsBefore) {
        _tree.Write(0, "shaders/A.shader", kTinyDescriptor);
        _tree.Write(0, "shaders/B.shader", kTinyDescriptor);
        _tree.Write(1, "Notes.txt", "kept");

        const CookReport report = CookContent(_tree.Sources(), _tree.Out(), _registry, &NoTools);

        size_t failedRows = 0;
        for (const CookRow& row : report.rows) {
            failedRows += row.outcome == CookOutcome::Failed ? 1 : 0;
        }
        ASSERT_EQ(failedRows, 1u) << report.ToText().c_str();
        const CookRow& row = Require(FindRow(report, 0, ""));
        ASSERT_EQ(row.messages.size(), 1u);
        EXPECT_TRUE(Contains(row.messages.front(), "slangc was not found")) << row.messages.front().c_str();
        EXPECT_EQ(Require(FindRow(report, 1, "Notes.txt")).outcome, CookOutcome::Copied);
        EXPECT_FALSE(PathExists(CookedShaderFile(0, "A.shaderbin")));
    }

    TEST_F(ShaderCookTest, AContentTreeWithoutShadersNeedsNoTools) {
        _tree.Write(0, "Notes.txt", "kept");
        EXPECT_TRUE(CookContent(_tree.Sources(), _tree.Out(), _registry, &NoTools).Ok());
    }

    TEST_F(ShaderCookTest, ADescriptorAndAShaderbinOfOneStemInOneLayerFail) {
        _tree.Write(0, "shaders/Tiny.shaderbin", "bytes");
        _tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);

        const CookReport report = CookContent(_tree.Sources(), _tree.Out(), _registry, &NoTools);
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Tiny.shader")).outcome, CookOutcome::Failed);
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Tiny.shaderbin")).outcome, CookOutcome::Failed);
    }

    TEST_F(ShaderCookTest, AShaderbinOfASourceLayerWithoutADescriptorFails) {
        _tree.Write(0, "shaders/Lone.shaderbin", "garbage");

        const CookReport report = CookContent(_tree.Sources(), _tree.Out(), _registry, &NoTools);
        EXPECT_EQ(Require(FindRow(report, 0, "shaders/Lone.shaderbin")).outcome, CookOutcome::Failed);
        EXPECT_FALSE(report.Ok());
    }

    TEST_F(ShaderCookTest, VerifyRefusesWhatTheCookDoesNotWrite) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTiny();
        ASSERT_TRUE(Cook().Ok());
        const Vector<uint8_t> tiny = ReadFileBytes(CookedShaderFile(0, "Tiny.shaderbin"));

        // A source left in the cooked layer, a shader nothing is made from, and a file that holds another shader
        WriteFile(CookedShaderFile(0, "Tiny.slang"), "source");
        WriteFile(CookedShaderFile(0, "Stray.shaderbin"), StringView(reinterpret_cast<const char*>(tiny.data()), tiny.size()));
        const CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), _registry);

        EXPECT_FALSE(verified.Ok());
        EXPECT_EQ(Require(FindRow(verified, 0, "shaders/Tiny.slang")).outcome, CookOutcome::Failed);
        EXPECT_TRUE(Contains(MessageOf(verified, 0, "shaders/Stray.shaderbin"), "nothing it is made from")) << MessageOf(verified, 0, "shaders/Stray.shaderbin").c_str();
        EXPECT_EQ(Require(FindRow(verified, 0, "shaders/Tiny.shader")).outcome, CookOutcome::Cooked);
    }

    TEST_F(ShaderCookTest, VerifyRefusesAShaderbinThatWasCopied) {
        // The cook fails a .shaderbin that no .shader makes; a cooked layer that carries the same bytes must not pass for a cook that copied it
        _tree.Write(0, "shaders/Lone.shaderbin", "bytes");
        _tree.Write(0, "Notes.txt", "kept");
        ASSERT_FALSE(CookContent(_tree.Sources(), _tree.Out(), _registry, &NoTools).Ok());
        WriteFile(CookedShaderFile(0, "Lone.shaderbin"), "bytes");
        WriteFile(_tree.OutConfig(0) / "Notes.txt", "kept");

        const CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), _registry);
        const CookRow& lone = Require(FindRow(verified, 0, "shaders/Lone.shaderbin"));
        EXPECT_EQ(lone.outcome, CookOutcome::Failed);
        EXPECT_TRUE(Contains(MessageOf(verified, 0, "shaders/Lone.shaderbin"), "never copied")) << MessageOf(verified, 0, "shaders/Lone.shaderbin").c_str();
        EXPECT_EQ(Require(FindRow(verified, 0, "Notes.txt")).outcome, CookOutcome::Copied);
    }

    TEST_F(ShaderCookTest, VerifyChecksTheNameTheFormsAndTheStages) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        WriteTiny();
        ASSERT_TRUE(Cook().Ok());
        const Path cooked = CookedShaderFile(0, "Tiny.shaderbin");

        auto bytes = ReadFileBytes(cooked);
        auto shader = ReadShaderBinary(Span<const uint8_t>(bytes.data(), bytes.size()));
        CompiledShader changed = Require(shader);
        changed.name = "Other";
        const Vector<uint8_t> renamed = WriteShaderBinary(changed);
        WriteFile(cooked, StringView(reinterpret_cast<const char*>(renamed.data()), renamed.size()));
        EXPECT_TRUE(Contains(MessageOf(VerifyCooked(_tree.Sources(), _tree.Out(), _registry), 0, "shaders/Tiny.shader"), "holds the shader 'Other'"));

        changed.name = "Tiny";
        changed.blobs = {};
        changed.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, {1});
        changed.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, {2});
        const Vector<uint8_t> fewer = WriteShaderBinary(changed);
        WriteFile(cooked, StringView(reinterpret_cast<const char*>(fewer.data()), fewer.size()));
        EXPECT_TRUE(Contains(MessageOf(VerifyCooked(_tree.Sources(), _tree.Out(), _registry), 0, "shaders/Tiny.shader"), "has no VulkanSpirv form"));

        changed = Require(ReadShaderBinary(Span<const uint8_t>(bytes.data(), bytes.size())));
        changed.reflection.fragmentStage = false;
        changed.blobs = {};
        changed.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {1});
        changed.blobs.Set(ShaderForm::SdlSpirv, ShaderStage::Vertex, {1});
        changed.blobs.Set(ShaderForm::Metal, ShaderStage::Vertex, {1});
        changed.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, {1});
        const Vector<uint8_t> depthOnly = WriteShaderBinary(changed);
        WriteFile(cooked, StringView(reinterpret_cast<const char*>(depthOnly.data()), depthOnly.size()));
        EXPECT_TRUE(Contains(MessageOf(VerifyCooked(_tree.Sources(), _tree.Out(), _registry), 0, "shaders/Tiny.shader"), "fragment stage"));
    }

    TEST_F(ShaderCookTest, VerifyRefusesAMissingOrBrokenShaderbin) {
        _tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        MakeDirectory(_tree.OutConfig(0));
        MakeDirectory(_tree.OutConfig(1));
        CookReport verified = VerifyCooked(_tree.Sources(), _tree.Out(), _registry);
        EXPECT_EQ(Require(FindRow(verified, 0, "shaders/Tiny.shader")).outcome, CookOutcome::Failed);
        EXPECT_TRUE(Contains(MessageOf(verified, 0, "shaders/Tiny.shader"), "not in the cooked layer"));

        WriteFile(CookedShaderFile(0, "Tiny.shaderbin"), "garbage");
        verified = VerifyCooked(_tree.Sources(), _tree.Out(), _registry);
        EXPECT_TRUE(Contains(MessageOf(verified, 0, "shaders/Tiny.shader"), "refused")) << MessageOf(verified, 0, "shaders/Tiny.shader").c_str();
    }

}  // namespace BECore::Tests
