#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderDiagnostics.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTiny = "Tiny";

        void WriteCooked(const CookTestTree& tree, size_t layer, StringView fileName, const CompiledShader& shader) {
            const Vector<uint8_t> bytes = WriteShaderBinary(shader);
            tree.Write(layer, Format("shaders/{}", fileName), StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

        /// Takes a second and a third vertex input from the macros of two includes: `Direct.slangh`, which the source includes, and `Inner.slangh`,
        /// which `Outer.slangh` includes
        constexpr StringView kIncludingSource = "#include \"ShaderBindings.slangh\"\n"
                                                "#include \"Direct.slangh\"\n"
                                                "#include \"Outer.slangh\"\n"
                                                R"(
struct FrameConstants { float4x4 projection; };
BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
#ifdef DIRECT_INPUT
    [[vk::location(1)]] float2 uv : TEXCOORD0;
#endif
#ifdef NESTED_INPUT
    [[vk::location(2)]] float2 extra : TEXCOORD1;
#endif
};

[shader("vertex")]
float4 vsMain(VertexInput input) : SV_Position {
    return mul(frame.projection, float4(input.position, 0.0, 1.0));
}

[shader("fragment")]
float4 fsMain() : SV_Target {
    return float4(1.0, 1.0, 1.0, 1.0);
}
)";

        /// The lower layer's shader and includes, which define nothing, and the upper layer's includes of two of those names
        void WriteOverriddenIncludes(const CookTestTree& tree) {
            tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
            tree.Write(0, "shaders/Tiny.slang", kIncludingSource);
            WriteTinyBindings(tree, 0);
            tree.Write(0, "shaders/Direct.slangh", "");
            tree.Write(0, "shaders/Outer.slangh", "#include \"Inner.slangh\"\n");
            tree.Write(0, "shaders/Inner.slangh", "");
            tree.Write(1, "shaders/Direct.slangh", "#define DIRECT_INPUT\n");
            tree.Write(1, "shaders/Inner.slangh", "#define NESTED_INPUT\n");
        }

        /// What a locator, a function pointer with no state of its own, was asked
        int toolSearches = 0;

        Optional<ShaderToolPaths> FindNoTools() {
            ++toolSearches;
            return std::nullopt;
        }

        Optional<ShaderToolPaths> FindToolsAtTheSecondSearch() {
            return ++toolSearches == 1 ? std::nullopt : TestShaderTools();
        }

        /// A `slangc` that no process can be started from
        Optional<ShaderToolPaths> FindAToolThatCannotStart() {
            ++toolSearches;
            ShaderToolPaths tools;
            tools.slangc = String((TestTempDirectory("nosuchtool") / "slangc").View());
            return tools;
        }

        bool AnyFindingHas(const Vector<String>& findings, StringView part) {
            for (const String& finding : findings) {
                if (finding.find(part.data(), 0, part.size()) != String::npos) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TEST(ShaderLibraryTest, CookedFilesLoadAndTheTopLayerWins) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Tiny.shaderbin", MakeCooked(kTiny, 64));
        WriteCooked(tree, 1, "Tiny.shaderbin", MakeCooked(kTiny, 128));
        WriteCooked(tree, 0, "Other.shaderbin", MakeCooked("Other", 16));

        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(tree.Sources(), findings);

        EXPECT_TRUE(findings.empty());
        EXPECT_EQ(library.Count(), 2u);
        EXPECT_EQ(Require(library.Find(PoolString::Intern(kTiny))).reflection.frameConstantsSize, 128u);
        EXPECT_EQ(library.Find("NotThere"_intern), nullptr);
    }

    TEST(ShaderLibraryTest, ABadCookedFileIsAFindingAndTheRestLoad) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Tiny.shaderbin", MakeCooked(kTiny, 64));
        tree.Write(0, "shaders/Broken.shaderbin", "not a shader");
        WriteCooked(tree, 0, "Named.shaderbin", MakeCooked("Another", 64));

        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(tree.Sources(), findings);

        EXPECT_EQ(findings.size(), 2u) << findings.size();
        EXPECT_TRUE(AnyFindingHas(findings, "config/shaders/Broken.shaderbin"));
        EXPECT_TRUE(AnyFindingHas(findings, "config/shaders/Named.shaderbin: the file holds the shader 'Another'"));
        EXPECT_NE(library.Find(PoolString::Intern(kTiny)), nullptr);
        EXPECT_EQ(library.Count(), 1u);
    }

    TEST(ShaderLibraryTest, OnlyTheShadersFolderIsRead) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Deep.shaderbin", MakeCooked("Deep", 64));
        tree.Write(0, "shaders/sub/Nested.shaderbin", "ignored");
        tree.Write(0, "Loose.shaderbin", "ignored");

        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(tree.Sources(), findings);

        EXPECT_TRUE(findings.empty());
        EXPECT_EQ(library.Count(), 1u);
    }

    TEST(ShaderLibraryTest, ADescriptorIsCompiledWhenNothingIsCooked) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), MakeEnvironment(tree), findings);

        EXPECT_TRUE(findings.empty()) << (findings.empty() ? "" : findings.front().c_str());
        const CompiledShader& tiny = Require(library.Find(PoolString::Intern(kTiny)));
        EXPECT_EQ(tiny.name, "Tiny");
        EXPECT_EQ(tiny.reflection.frameConstantsSize, 64u);
        EXPECT_EQ(tiny.reflection.vertexLocations, (Vector<uint32_t>{0}));
        EXPECT_TRUE(tiny.blobs.Has(ShaderForm::VulkanSpirv, ShaderStage::Fragment));
    }

    TEST(ShaderLibraryTest, ACookedShaderIsNotCompiledAgain) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Tiny.shaderbin", MakeCooked(kTiny, 64));
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);

        ShaderLibrary library;
        Vector<String> findings;
        library.LoadCooked(tree.Sources(), findings);
        // No tools in this environment: a compile would be a finding, so the shader the file gave is the one that stays
        library.CompileDescriptors(tree.Sources(), {}, findings);

        EXPECT_TRUE(findings.empty());
        EXPECT_EQ(Require(library.Find(PoolString::Intern(kTiny))).blobs.Find(ShaderForm::VulkanSpirv, ShaderStage::Vertex)->size(), 4u);
    }

    TEST(ShaderLibraryTest, ALayerAboveReplacesTheSourceAndKeepsTheIncludesOfTheLayerBelow) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        // The game's layer brings a source with a second input and no include of its own
        tree.Write(1, "shaders/Tiny.slang", TinySource(true));

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), MakeEnvironment(tree), findings);

        EXPECT_TRUE(findings.empty()) << (findings.empty() ? "" : findings.front().c_str());
        EXPECT_EQ(Require(library.Find(PoolString::Intern(kTiny))).reflection.vertexLocations, (Vector<uint32_t>{0, 1}));
    }

    TEST(ShaderLibraryTest, ALayerAboveReplacesAnIncludeThatLiesBesideASourceOfTheLayerBelow) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        WriteOverriddenIncludes(tree);

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), MakeEnvironment(tree), findings);

        EXPECT_TRUE(findings.empty()) << (findings.empty() ? "" : findings.front().c_str());
        EXPECT_EQ(Require(library.Find(PoolString::Intern(kTiny))).reflection.vertexLocations, (Vector<uint32_t>{0, 1, 2}));
    }

    TEST(ShaderLibraryTest, AShaderWithAnOverriddenIncludeHasOneSetOfBytesInEveryWorkFolder) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        WriteOverriddenIncludes(tree);
        ShaderCompileEnvironment first = MakeEnvironment(tree);
        first.forms = {kAllShaderForms.begin(), kAllShaderForms.end()};
        ShaderCompileEnvironment second = first;
        second.workFolder = String((tree.Root() / "other work").View());
        MakeDirectory(tree.Root() / "other work");

        ShaderLibrary one;
        ShaderLibrary two;
        Vector<String> findings;
        one.CompileDescriptors(tree.Sources(), first, findings);
        two.CompileDescriptors(tree.Sources(), second, findings);

        ASSERT_TRUE(findings.empty()) << findings.front().c_str();
        EXPECT_EQ(Require(one.Find(PoolString::Intern(kTiny))), Require(two.Find(PoolString::Intern(kTiny))));
    }

    TEST(ShaderLibraryTest, AnErrorInAnOverridingIncludeNamesTheFileOfItsLayer) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        WriteOverriddenIncludes(tree);
        tree.Write(1, "shaders/Direct.slangh", "float broken() { return nope; }\n");

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), MakeEnvironment(tree), findings);

        const String file((tree.SourceConfig(1) / "shaders/Direct.slangh").View());
        ASSERT_EQ(findings.size(), 1u);
        const Vector<ShaderDiagnostic> diagnostics = ParseShaderDiagnostics(findings.front(), "config/shaders/Tiny.shader");
        ASSERT_FALSE(diagnostics.empty());
        EXPECT_EQ(diagnostics.front().file, file) << findings.front().c_str();
    }

    TEST(ShaderLibraryTest, ABadDescriptorOrSourceIsAFindingNamingTheFile) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/NoSource.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Unknown.shader", R"(<Shader source="Tiny.slang" vertexEntry="vsMain" mystery="1"/>)");
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), MakeEnvironment(tree), findings);

        EXPECT_EQ(library.Count(), 0u);
        EXPECT_TRUE(AnyFindingHas(findings, "config/shaders/NoSource.shader: the source 'Tiny.slang' is in no layer"));
        EXPECT_TRUE(AnyFindingHas(findings, "config/shaders/Unknown.shader"));
        EXPECT_TRUE(AnyFindingHas(findings, "config/shaders/Tiny.shader: the source 'Tiny.slang' is in no layer"));
    }

    TEST(ShaderLibraryTest, MissingToolsAreOneFindingNotOnePerShader) {
        CookTestTree tree;
        tree.Write(0, "shaders/A.shader", kTinyDescriptor);
        tree.Write(0, "shaders/B.shader", kTinyDescriptor);
        tree.Write(0, "shaders/C.shader", kTinyDescriptor);

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), {}, findings);

        ASSERT_EQ(findings.size(), 1u);
        EXPECT_NE(findings.front().find("slangc was not found"), String::npos) << findings.front().c_str();
        EXPECT_NE(findings.front().find("3 shader(s)"), String::npos);
    }

    TEST(ShaderLibraryTest, ACompileThatFailsLeavesTheOthers) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Good.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        tree.Write(0, "shaders/Bad.shader", R"(<Shader source="Bad.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)");
        tree.Write(0, "shaders/Bad.slang", "this is not slang");
        WriteTinyBindings(tree, 0);

        ShaderLibrary library;
        Vector<String> findings;
        library.CompileDescriptors(tree.Sources(), MakeEnvironment(tree), findings);

        EXPECT_NE(library.Find("Good"_intern), nullptr);
        EXPECT_EQ(library.Find("Bad"_intern), nullptr);
        ASSERT_EQ(findings.size(), 1u);
        EXPECT_NE(findings.front().find("config/shaders/Bad.shader: VulkanSpirv Vertex stage of Bad.slang"), String::npos) << findings.front().c_str();
    }

    TEST(ShaderLibraryTest, ResolveCompilesADescriptorOnceAndKeepsTheShader) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, MakeEnvironment(tree), findings);

        EXPECT_TRUE(findings.empty());
        EXPECT_EQ(library.Count(), 0u) << "indexing compiles nothing";
        const CompiledShader* first = library.Resolve(PoolString::Intern(kTiny));
        const CompiledShader* second = library.Resolve(PoolString::Intern(kTiny));

        ASSERT_NE(first, nullptr);
        EXPECT_EQ(first, second);
        EXPECT_EQ(first->reflection.frameConstantsSize, 64u);
        EXPECT_EQ(library.Count(), 1u);
    }

    TEST(ShaderLibraryTest, ACompileGoesThroughTheCache) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        const Path folder = tree.Root() / "cache";
        ShaderCache cache(folder);
        CompiledShader fromFirst;
        {
            ShaderLibrary library;
            Vector<String> findings;
            library.Index(tree.Sources(), &cache, MakeEnvironment(tree), findings);
            fromFirst = Require(library.Resolve(PoolString::Intern(kTiny)));
        }
        size_t entries = 0;
        static_cast<void>(WalkDirectory(folder.View(), WalkMode::Folder, [&](StringView, FileKind kind) {
            entries += kind == FileKind::File ? 1 : 0;
            return true;
        }));

        ShaderLibrary second;
        Vector<String> findings;
        second.Index(tree.Sources(), &cache, MakeEnvironment(tree), findings);

        EXPECT_EQ(entries, 1u);
        EXPECT_EQ(Require(second.Resolve(PoolString::Intern(kTiny))), fromFirst);
    }

    TEST(ShaderLibraryTest, ACookedShaderIsPreferredToItsDescriptor) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Tiny.shaderbin", MakeCooked(kTiny, 64));
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        ShaderLibrary library;
        Vector<String> findings;
        LogRecorder log;

        // No tools in this environment: a compile would be an error in the log and no shader
        library.Index(tree.Sources(), nullptr, {}, findings);
        const CompiledShader* resolved = library.Resolve(PoolString::Intern(kTiny));
        LogEvent::Flush();

        ASSERT_NE(resolved, nullptr);
        EXPECT_EQ(resolved->blobs.Find(ShaderForm::VulkanSpirv, ShaderStage::Vertex)->size(), 4u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Tiny"}), 0u);
    }

    TEST(ShaderLibraryTest, TheNamesAreTheCompiledAndTheDescribedOnesSortedAndEachOnce) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Tiny.shaderbin", MakeCooked(kTiny, 64));
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Zebra.shader", kTinyDescriptor);
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        library.Add(MakeCooked("Added", 64));

        EXPECT_EQ(library.GetNames(), (Vector<ShaderId>{"Added"_intern, PoolString::Intern(kTiny), "Zebra"_intern}));
    }

    TEST(ShaderLibraryTest, AnUnknownNameIsNullAndSaysNothing) {
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        LogRecorder log;

        EXPECT_EQ(library.Resolve("NotThere"_intern), nullptr);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"NotThere"}), 0u);
    }

    TEST(ShaderLibraryTest, AShaderThatDoesNotCompileIsNullAndLoggedOnce) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Bad.shader", R"(<Shader source="Bad.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)");
        tree.Write(0, "shaders/Bad.slang", "this is not slang");
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, MakeEnvironment(tree), findings);
        LogRecorder log;

        EXPECT_EQ(library.Resolve("Bad"_intern), nullptr);
        EXPECT_EQ(library.Resolve("Bad"_intern), nullptr);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Bad", "VulkanSpirv Vertex stage"}), 1u);
    }

    TEST(ShaderLibraryTest, WithoutSlangcADescriptorIsNullAndOneLogLine) {
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        LogRecorder log;

        EXPECT_EQ(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        EXPECT_EQ(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Tiny", "slangc was not found"}), 1u);
    }

    TEST(ShaderLibraryTest, AToolSearchThatFoundNothingIsMadeAgainUpToABound) {
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        ShaderLibrary library;
        Vector<String> findings;
        toolSearches = 0;
        library.IndexForRun(tree.Sources(), nullptr, findings, &FindNoTools);
        LogRecorder log;

        for (uint32_t ask = 0; ask < kMaxShaderToolAttempts + 2; ++ask) {
            EXPECT_EQ(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        }
        LogEvent::Flush();

        EXPECT_EQ(toolSearches, static_cast<int>(kMaxShaderToolAttempts));
        EXPECT_EQ(log.Count(LogLevel::Error, {"Tiny", "was not found or did not run"}), kMaxShaderToolAttempts);
    }

    TEST(ShaderLibraryTest, AShaderRefusedForWantOfToolsCompilesOnceALaterSearchFindsThem) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        ShaderLibrary library;
        Vector<String> findings;
        toolSearches = 0;
        library.IndexForRun(tree.Sources(), nullptr, findings, &FindToolsAtTheSecondSearch);

        EXPECT_EQ(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        EXPECT_NE(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        EXPECT_TRUE(library.GetProblems().empty());
    }

    TEST(ShaderLibraryTest, ACompileWhoseToolCannotStartIsTriedAgainUpToABound) {
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        ShaderLibrary library;
        Vector<String> findings;
        toolSearches = 0;
        library.IndexForRun(tree.Sources(), nullptr, findings, &FindAToolThatCannotStart);
        LogRecorder log;

        for (uint32_t ask = 0; ask < kMaxShaderToolAttempts + 2; ++ask) {
            EXPECT_EQ(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        }
        LogEvent::Flush();

        EXPECT_EQ(toolSearches, 1);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Tiny", "VulkanSpirv Vertex stage"}), kMaxShaderToolAttempts);
    }

    TEST(ShaderLibraryTest, ACompileLeavesNoWorkFolderInTheCache) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        const Path folder = tree.Root() / "cache";
        ShaderCache cache(folder);
        ShaderLibrary library;
        Vector<String> findings;
        library.IndexForRun(tree.Sources(), &cache, findings);

        EXPECT_NE(library.Resolve(PoolString::Intern(kTiny)), nullptr);

        size_t folders = 0;
        size_t files = 0;
        static_cast<void>(WalkDirectory(folder.View(), WalkMode::Folder, [&](StringView, FileKind kind) {
            folders += kind == FileKind::Directory ? 1 : 0;
            files += kind == FileKind::File ? 1 : 0;
            return true;
        }));
        EXPECT_EQ(folders, 0u) << "the library is never destroyed in a program, so a work folder must go with its compile";
        EXPECT_EQ(files, 1u);
    }

    TEST(ShaderLibraryTest, ACacheFolderThatCannotBeMadeStillLetsTheShaderCompile) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        WriteFile(tree.Root() / "blocked", StringView("a file where a folder is needed"));
        ShaderCache cache(tree.Root() / "blocked" / "cache");
        ShaderLibrary library;
        Vector<String> findings;
        library.IndexForRun(tree.Sources(), &cache, findings);
        LogRecorder log;

        EXPECT_NE(library.Resolve(PoolString::Intern(kTiny)), nullptr);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Tiny"}), 0u);
    }

    TEST(ShaderLibraryTest, RefreshSeesALayerMountedLater) {
        CookTestTree tree;
        WriteCooked(tree, 0, "Early.shaderbin", MakeCooked("Early", 64));
        const Path lateConfig = tree.Root() / "late" / "config";
        const Vector<uint8_t> late = WriteShaderBinary(MakeCooked("Late", 32));
        WriteFile(lateConfig / "shaders/Late.shaderbin", StringView(reinterpret_cast<const char*>(late.data()), late.size()));
        FileSystem layers;
        ASSERT_TRUE(layers.Mount(MountPoints::config, tree.SourceConfig(0)));
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(layers, nullptr, {}, findings);
        EXPECT_EQ(library.Resolve("Late"_intern), nullptr);

        ASSERT_TRUE(layers.Mount(MountPoints::config, lateConfig));
        library.Refresh();

        EXPECT_NE(library.Resolve("Late"_intern), nullptr);
        EXPECT_NE(library.Resolve("Early"_intern), nullptr);
    }

}  // namespace BECore::Tests
