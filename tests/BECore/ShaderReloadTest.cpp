#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderDiagnostics.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kBrokenLine = "    output.color = float4(undefinedThing, 1.0, 1.0, 1.0);";

        class ReplacedRecorder : public SubscriptionHolder {
        public:
            explicit ReplacedRecorder(const ShaderLibrary& library) : _library(library) {
                Subscribe<RenderEvents::ShaderReplacedEvent, &ReplacedRecorder::OnReplaced>(this);
            }

            void OnReplaced(const RenderEvents::ShaderReplacedEvent& event) {
                replaced.push_back(event.shader);
                revisionsSeen.push_back(_library.GetRevision(event.shader));
            }

            Vector<PoolString> replaced;
            Vector<uint64_t> revisionsSeen;

        private:
            const ShaderLibrary& _library;
        };

        void WriteDescriptor(const CookTestTree& tree, StringView name, StringView source) {
            tree.Write(0, Format("shaders/{}.shader", name), Format(R"(<Shader source="{}" vertexEntry="vsMain" fragmentEntry="fsMain"/>)", source));
        }

        String ShaderPath(StringView file) {
            return Format("config/shaders/{}", file);
        }

        Vector<ShaderId> Affected(ShaderLibrary& library, std::initializer_list<StringView> files) {
            Vector<PoolString> paths;
            for (const StringView file : files) {
                paths.push_back(PoolString::Intern(ShaderPath(file)));
            }
            return library.FindShadersToReload(Span<const PoolString>(paths.data(), paths.size()));
        }

        /// A source that declares what `TinySource(false)` does, with the line `output.color = ...` swapped for @p colorLine
        String TinySourceWith(StringView colorLine) {
            const String source = TinySource(false);
            const StringView text = source;
            const size_t start = text.find("    output.color");
            const size_t end = text.find('\n', start);
            return Format("{}{}{}", text.substr(0, start), colorLine, text.substr(end));
        }

        uint32_t LineOf(StringView text, StringView part) {
            const size_t found = text.find(part);
            return 1 + static_cast<uint32_t>(std::ranges::count(text.substr(0, found), '\n'));
        }

        /// What a reload does on the main thread: the job of the shader, run here, and its result applied
        bool Reload(ShaderLibrary& library, ShaderId id) {
            auto job = library.PrepareReload(id);
            if (!job) {
                library.ReportProblem(id, std::move(job.error()));
                return false;
            }
            auto compiled = job->Run();
            if (!compiled) {
                library.ReportProblem(id, std::move(compiled.error()));
                return false;
            }
            library.Replace(std::move(*compiled));
            return true;
        }

    }  // namespace

    TEST(ShaderReloadTest, AChangedFileNamesTheShadersBuiltFromIt) {
        CookTestTree tree;
        WriteDescriptor(tree, "First", "Shared.slang");
        WriteDescriptor(tree, "Second", "Second.slang");
        WriteDescriptor(tree, "Third", "Shared.slang");
        WriteDescriptor(tree, "Unused", "Shared.slang");
        WriteDescriptor(tree, "ImGui", "Shared.slang");
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        for (const StringView name : {"First", "Second", "Third", "ImGui"}) {
            library.Add(MakeCooked(name, 64));
        }

        EXPECT_EQ(Affected(library, {"First.shader"}), (Vector<ShaderId>{"First"_intern}));
        EXPECT_EQ(Affected(library, {"Unused.shader"}), (Vector<ShaderId>{"Unused"_intern})) << "a changed descriptor is read whether or not it was asked for";
        EXPECT_EQ(Affected(library, {"Shared.slang"}), (Vector<ShaderId>{"First"_intern, "Third"_intern}));
        EXPECT_EQ(Affected(library, {"Common.slangh"}), (Vector<ShaderId>{"First"_intern, "Second"_intern, "Third"_intern}));
        EXPECT_EQ(Affected(library, {"Shared.slang", "First.shader", "Common.slangh"}), (Vector<ShaderId>{"First"_intern, "Second"_intern, "Third"_intern}));
        EXPECT_TRUE(Affected(library, {"ImGui.shader", "sub/First.shader", "First.shader~", "Notes.txt"}).empty());

        WriteDescriptor(tree, "Appeared", "Appeared.slang");
        EXPECT_EQ(Affected(library, {"Appeared.shader"}), (Vector<ShaderId>{"Appeared"_intern}));
        EXPECT_TRUE(library.Knows("Appeared"_intern));
    }

    TEST(ShaderReloadTest, ADeletedDescriptorTakesItsProblemWithItAndKeepsTheShader) {
        CookTestTree tree;
        WriteDescriptor(tree, "Gone", "Gone.slang");
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        library.Add(MakeCooked("Gone", 64));
        library.ReportProblem("Gone"_intern, {String("it broke")});
        RemoveFileIfPresent(tree.SourceConfig(0) / "shaders/Gone.shader");

        EXPECT_TRUE(Affected(library, {"Gone.shader"}).empty());

        EXPECT_TRUE(library.GetProblems().empty());
        EXPECT_NE(library.Find("Gone"_intern), nullptr);
    }

    TEST(ShaderReloadTest, AShaderThatFailedIsTriedAgainAfterAChange) {
        CookTestTree tree;
        WriteDescriptor(tree, "Broken", "Broken.slang");
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        // No tools in this environment: the first compile fails, and its findings are the shader's problem
        ASSERT_EQ(library.Resolve("Broken"_intern), nullptr);
        ASSERT_EQ(library.GetProblems().size(), 1u);
        EXPECT_EQ(library.GetProblems().front().descriptorFile, ShaderPath("Broken.shader"));
        EXPECT_NE(library.GetProblems().front().findings.front().find("slangc was not found"), String::npos);

        EXPECT_EQ(Affected(library, {"Broken.slang"}), (Vector<ShaderId>{"Broken"_intern}));
        EXPECT_EQ(Affected(library, {"Common.slangh"}), (Vector<ShaderId>{"Broken"_intern}));
    }

    TEST(ShaderReloadTest, AProblemKeepsTheShaderInUseAndRefreshForgetsIt) {
        CookTestTree tree;
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, {}, findings);
        library.Add(MakeCooked("Zebra", 64));
        const uint64_t before = library.GetProblemsRevision();

        library.ReportProblem("Zebra"_intern, {String("first")});
        library.ReportProblem("Ant"_intern, {String("other")});
        library.ReportProblem("Zebra"_intern, {String("second")});

        ASSERT_EQ(library.GetProblems().size(), 2u);
        EXPECT_EQ(library.GetProblems()[0].id, "Ant"_intern);
        EXPECT_EQ(library.GetProblems()[1].findings, (Vector<String>{String("second")}));
        EXPECT_GT(library.GetProblemsRevision(), before);
        EXPECT_NE(library.Find("Zebra"_intern), nullptr);
        EXPECT_EQ(library.GetRevision(), 0u);

        const uint64_t reported = library.GetProblemsRevision();
        library.Refresh();
        EXPECT_TRUE(library.GetProblems().empty());
        EXPECT_GT(library.GetProblemsRevision(), reported);
    }

    TEST(ShaderReloadTest, ReplaceMovesTheRevisionsForgetsTheProblemAndTellsTheListeners) {
        ShaderLibrary library;
        library.Add(MakeCooked("Tiny", 64));
        library.Add(MakeCooked("Other", 64));
        library.ReportProblem("Tiny"_intern, {String("it broke")});
        ReplacedRecorder recorder(library);

        library.Replace(MakeCooked("Tiny", 128));

        EXPECT_EQ(Require(library.Find("Tiny"_intern)).reflection.frameConstantsSize, 128u);
        EXPECT_GT(library.GetRevision(), 0u);
        EXPECT_EQ(library.GetRevision("Tiny"_intern), library.GetRevision());
        EXPECT_EQ(library.GetRevision("Other"_intern), 0u);
        EXPECT_TRUE(library.GetProblems().empty());
        EXPECT_EQ(recorder.replaced, (Vector<PoolString>{"Tiny"_intern}));
        EXPECT_EQ(recorder.revisionsSeen, (Vector<uint64_t>{library.GetRevision()})) << "a listener reads the new state";

        const uint64_t first = library.GetRevision("Tiny"_intern);
        library.Replace(MakeCooked("Other", 32));
        EXPECT_GT(library.GetRevision("Other"_intern), first);
        EXPECT_EQ(library.GetRevision("Tiny"_intern), first);
    }

    TEST(ShaderReloadTest, ABrokenEditIsAProblemAtItsLineAndTheShaderStaysUntilItIsFixed) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, MakeEnvironment(tree), findings);
        const CompiledShader good = Require(library.Resolve("Tiny"_intern));
        const String broken = TinySourceWith(kBrokenLine);
        tree.Write(0, "shaders/Tiny.slang", broken);

        ASSERT_EQ(Affected(library, {"Tiny.slang"}), (Vector<ShaderId>{"Tiny"_intern}));
        EXPECT_FALSE(Reload(library, "Tiny"_intern));

        EXPECT_EQ(Require(library.Find("Tiny"_intern)), good);
        EXPECT_EQ(library.GetRevision(), 0u);
        ASSERT_EQ(library.GetProblems().size(), 1u);
        const ShaderProblem& problem = library.GetProblems().front();
        const Vector<ShaderDiagnostic> diagnostics = ParseShaderDiagnostics(problem.findings.front(), problem.descriptorFile);
        const ShaderDiagnostic& error = At(diagnostics, 0);
        EXPECT_TRUE(StringView(error.file).ends_with("Tiny.slang")) << error.file.c_str();
        EXPECT_EQ(error.line, LineOf(broken, kBrokenLine)) << problem.findings.front().c_str();
        EXPECT_NE(error.message.find("undefinedThing"), String::npos) << error.message.c_str();

        tree.Write(0, "shaders/Tiny.slang", TinySourceWith("    output.color = float4(0.5, 0.5, 0.5, 1.0);"));
        EXPECT_TRUE(Reload(library, "Tiny"_intern));

        EXPECT_TRUE(library.GetProblems().empty());
        EXPECT_NE(Require(library.Find("Tiny"_intern)), good);
        EXPECT_GT(library.GetRevision("Tiny"_intern), 0u);
    }

    TEST(ShaderReloadTest, AShaderFromACookedFileIsBuiltAgainFromItsDescriptor) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        const Vector<uint8_t> cooked = WriteShaderBinary(MakeCooked("Tiny", 16));
        tree.Write(0, "shaders/Tiny.shaderbin", StringView(reinterpret_cast<const char*>(cooked.data()), cooked.size()));
        tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        ShaderLibrary library;
        Vector<String> findings;
        library.Index(tree.Sources(), nullptr, MakeEnvironment(tree), findings);
        ASSERT_EQ(Require(library.Resolve("Tiny"_intern)).reflection.frameConstantsSize, 16u);

        EXPECT_TRUE(Reload(library, "Tiny"_intern));

        EXPECT_EQ(Require(library.Find("Tiny"_intern)).reflection.frameConstantsSize, 64u);
    }

}  // namespace BECore::Tests
