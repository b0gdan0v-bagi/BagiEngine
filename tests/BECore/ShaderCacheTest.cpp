#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Printers.h>
#include <SDL3/SDL_platform_defines.h>
#include <atomic>
#include <thread>

namespace BECore::Tests {

    namespace {

        constexpr StringView kName = "Tiny";
        constexpr StringView kVersions = "slangc 1";

        CompiledShader MakeShader(StringView name, uint32_t frameConstantsSize) {
            CompiledShader shader;
            shader.name = String(name);
            shader.reflection.frameConstantsSize = frameConstantsSize;
            shader.reflection.vertexLocations = {0};
            shader.reflection.fragmentStage = true;
            shader.reflection.drawConstantsSize = 16;
            shader.reflection.parameters = {{.name = "gloss", .offset = 0, .components = 1, .defaultValue = {0.5f}}};
            shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {1, 2, 3, 4});
            shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Fragment, {5, 6});
            return shader;
        }

        /// The request a key is made of, over the two layers of @p tree (the upper one first, as `MakeShaderCompileRequest` lists them)
        ShaderCompileRequest MakeRequest(const CookTestTree& tree) {
            ShaderCompileRequest request;
            request.descriptor = MakeDescriptor("Tiny.slang", "vsMain", "fsMain");
            request.sourcePath = String((tree.SourceConfig(1) / "shaders/Tiny.slang").View());
            for (size_t layer = CookTestTree::kLayers; layer > 0; --layer) {
                request.includeFolders.emplace_back((tree.SourceConfig(layer - 1) / "shaders").View());
            }
            request.forms = {ShaderForm::VulkanSpirv};
            return request;
        }

        void WriteSources(const CookTestTree& tree) {
            tree.Write(0, "shaders/ShaderBindings.slangh", "#define A 1");
            tree.Write(1, "shaders/Tiny.slang", "void main() {}");
        }

        String KeyOf(const CookTestTree& tree, StringView descriptorText = kTinyDescriptor, StringView versions = kVersions) {
            const Optional<String> key = ShaderCache::Key(descriptorText, MakeRequest(tree), versions);
            EXPECT_TRUE(key.has_value());
            return key.value_or(String());
        }

        /// A cache folder of this test alone, removed with the object
        class CacheFolder {
        public:
            CacheFolder() : _path(TestTempDirectory("shadercache")) {
                MakeEmptyDirectory(_path);
            }
            ~CacheFolder() {
                RemoveDirectory(_path);
            }
            CacheFolder(const CacheFolder&) = delete;
            CacheFolder& operator=(const CacheFolder&) = delete;

            const Path& Get() const {
                return _path;
            }

            Path FileOf(StringView name, StringView key) const {
                return _path / Format("{}-{}{}", name, key, kShaderCacheExtension);
            }

        private:
            Path _path;
        };

        size_t CountFiles(const Path& folder) {
            size_t count = 0;
            static_cast<void>(WalkDirectory(folder.View(), WalkMode::Folder, [&](StringView, FileKind kind) {
                count += kind == FileKind::File ? 1 : 0;
                return true;
            }));
            return count;
        }

    }  // namespace

    TEST(ShaderCacheTest, AMissCompilesAndWritesAndTheNextCallReadsTheFile) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        int compiles = 0;
        const auto compile = [&]() -> std::expected<CompiledShader, String> {
            ++compiles;
            return MakeShader(kName, 64);
        };

        const auto first = cache.GetOrCompile(kName, "k1", compile);
        const auto second = cache.GetOrCompile(kName, "k1", compile);

        ASSERT_TRUE(first && second);
        EXPECT_EQ(compiles, 1);
        EXPECT_EQ(*first, *second);
        EXPECT_TRUE(IsFile(folder.FileOf(kName, "k1")));
        EXPECT_EQ(CountFiles(folder.Get()), 1u);
    }

    TEST(ShaderCacheTest, AnotherKeyIsAnotherEntry) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        uint32_t size = 0;
        const auto compile = [&]() -> std::expected<CompiledShader, String> {
            size += 16;
            return MakeShader(kName, size);
        };

        const auto a = cache.GetOrCompile(kName, "a", compile);
        const auto b = cache.GetOrCompile(kName, "b", compile);

        ASSERT_TRUE(a && b);
        EXPECT_EQ(a->reflection.frameConstantsSize, 16u);
        EXPECT_EQ(b->reflection.frameConstantsSize, 32u);
    }

    TEST(ShaderCacheTest, AFailedCompileIsReturnedAndNothingIsWritten) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());

        const auto result = cache.GetOrCompile(kName, "k", []() -> std::expected<CompiledShader, String> { return std::unexpected(String("no good")); });

        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), "no good");
        EXPECT_EQ(CountFiles(folder.Get()), 0u);
    }

    TEST(ShaderCacheTest, EveryInputOfACompileChangesTheKey) {
        CookTestTree tree;
        WriteSources(tree);
        const String base = KeyOf(tree);
        EXPECT_EQ(KeyOf(tree), base);
        EXPECT_EQ(base.size(), 64u);

        EXPECT_NE(KeyOf(tree, R"(<Shader source="Tiny.slang" vertexEntry="vsMain" fragmentEntry="other"/>)"), base);
        EXPECT_NE(KeyOf(tree, kTinyDescriptor, "slangc 2"), base);

        ShaderCompileRequest moreForms = MakeRequest(tree);
        moreForms.forms.push_back(ShaderForm::Metal);
        EXPECT_NE(ShaderCache::Key(kTinyDescriptor, moreForms, kVersions), base);

        // An include of the lower layer, which nothing parses: its text counts
        tree.Write(0, "shaders/ShaderBindings.slangh", "#define A 2");
        const String afterInclude = KeyOf(tree);
        EXPECT_NE(afterInclude, base);

        // The source
        tree.Write(1, "shaders/Tiny.slang", "void main() { }");
        const String afterSource = KeyOf(tree);
        EXPECT_NE(afterSource, afterInclude);

        // A file the upper layer adds, even one no shader includes yet
        tree.Write(1, "shaders/ShaderBindings.slangh", "#define A 2");
        EXPECT_NE(KeyOf(tree), afterSource);
    }

    TEST(ShaderCacheTest, AnotherArgumentOfAToolIsAnotherKey) {
        CookTestTree tree;
        WriteSources(tree);
        ShaderCompileRequest request = MakeRequest(tree);
        request.forms = {ShaderForm::Metal};
        const Optional<String> base = ShaderCache::Key(kTinyDescriptor, request, kVersions);

        request.lineDirectives = false;

        EXPECT_NE(ShaderCache::Key(kTinyDescriptor, request, kVersions), base);
    }

    TEST(ShaderCacheTest, TheKeyHoldsNoPath) {
        CookTestTree tree;
        CookTestTree elsewhere;
        WriteSources(tree);
        WriteSources(elsewhere);
        ShaderCompileRequest request = MakeRequest(tree);
        ShaderCompileRequest moved = MakeRequest(elsewhere);
        request.forms = moved.forms = {ShaderForm::Metal, ShaderForm::GlslEs};
        moved.tools = {.slangc = "/elsewhere/slangc", .spirvCross = "/elsewhere/spirv-cross"};
        moved.workFolder = "/elsewhere/work";

        const Optional<String> key = ShaderCache::Key(kTinyDescriptor, request, kVersions);

        ASSERT_TRUE(key.has_value());
        EXPECT_EQ(ShaderCache::Key(kTinyDescriptor, moved, kVersions), key);
    }

    TEST(ShaderCacheTest, TheSameTextInAnotherLayerIsAnotherKey) {
        CookTestTree tree;
        WriteSources(tree);
        tree.Write(1, "shaders/Extra.slangh", "x");
        const String upper = KeyOf(tree);
        RemoveFileIfPresent(tree.SourceConfig(1) / "shaders/Extra.slangh");
        tree.Write(0, "shaders/Extra.slangh", "x");

        EXPECT_NE(KeyOf(tree), upper);
    }

    TEST(ShaderCacheTest, FilesThatAreNoShaderTextDoNotCount) {
        CookTestTree tree;
        WriteSources(tree);
        const String base = KeyOf(tree);

        tree.Write(0, "shaders/Notes.txt", "anything");
        tree.Write(0, "shaders/Other.shader", "<Shader/>");

        EXPECT_EQ(KeyOf(tree), base);
    }

    TEST(ShaderCacheTest, ASourceThatCannotBeReadHasNoKey) {
        CookTestTree tree;
        WriteSources(tree);
        ShaderCompileRequest request = MakeRequest(tree);
        request.sourcePath = String((tree.SourceConfig(1) / "shaders/Missing.slang").View());

        EXPECT_FALSE(ShaderCache::Key(kTinyDescriptor, request, kVersions));
    }

    TEST(ShaderCacheTest, ACorruptOrTruncatedFileIsAMissAndIsReplaced) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        int compiles = 0;
        const auto compile = [&]() -> std::expected<CompiledShader, String> {
            ++compiles;
            return MakeShader(kName, 64);
        };
        ASSERT_TRUE(cache.GetOrCompile(kName, "k", compile));
        const Path file = folder.FileOf(kName, "k");
        const Vector<uint8_t> whole = ReadFileBytes(file);

        WriteFile(file, "garbage");
        const auto afterGarbage = cache.GetOrCompile(kName, "k", compile);
        EXPECT_EQ(compiles, 2);
        EXPECT_EQ(ReadFileBytes(file), whole);

        ResizeFile(file, whole.size() / 2);
        const auto afterTruncation = cache.GetOrCompile(kName, "k", compile);
        EXPECT_EQ(compiles, 3);
        EXPECT_EQ(ReadFileBytes(file), whole);

        ASSERT_TRUE(afterGarbage && afterTruncation);
        static_cast<void>(cache.GetOrCompile(kName, "k", compile));
        EXPECT_EQ(compiles, 3);
    }

    TEST(ShaderCacheTest, AFileOfAnotherShaderUnderThisNameIsAMiss) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        const Vector<uint8_t> other = WriteShaderBinary(MakeShader("Other", 64));
        WriteFile(folder.FileOf(kName, "k"), StringView(reinterpret_cast<const char*>(other.data()), other.size()));
        int compiles = 0;

        const auto result = cache.GetOrCompile(kName, "k", [&]() -> std::expected<CompiledShader, String> {
            ++compiles;
            return MakeShader(kName, 64);
        });

        ASSERT_TRUE(result);
        EXPECT_EQ(compiles, 1);
        EXPECT_EQ(result->name, "Tiny");
    }

    TEST(ShaderCacheTest, ThreadsThatWriteTheSameKeyAllReadAWholeFile) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        constexpr size_t kThreads = 8;
        std::atomic<int> compiles{0};
        std::atomic<int> good{0};
        const CompiledShader expected = MakeShader(kName, 64);

        Vector<std::thread> threads;
        for (size_t i = 0; i < kThreads; ++i) {
            threads.emplace_back([&] {
                const auto result = cache.GetOrCompile(kName, "k", [&]() -> std::expected<CompiledShader, String> {
                    ++compiles;
                    return MakeShader(kName, 64);
                });
                good += result && *result == expected ? 1 : 0;
            });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }

        EXPECT_EQ(good.load(), static_cast<int>(kThreads));
        EXPECT_GE(compiles.load(), 1);
        EXPECT_EQ(CountFiles(folder.Get()), 1u) << "a part file was left behind";
        const auto again = cache.GetOrCompile(kName, "k", []() -> std::expected<CompiledShader, String> { return std::unexpected(String("must be read")); });
        ASSERT_TRUE(again);
        EXPECT_EQ(*again, expected);
    }

    TEST(ShaderCacheTest, AFolderThatCannotBeWrittenStillGivesTheShader) {
        CacheFolder holder;
        // A file where the folder should be: nothing can be made below it
        const Path blocker = holder.Get() / "blocker";
        WriteFile(blocker, "not a folder");
        ShaderCache cache(blocker);
        int compiles = 0;
        const auto compile = [&]() -> std::expected<CompiledShader, String> {
            ++compiles;
            return MakeShader(kName, 64);
        };

        const auto first = cache.GetOrCompile(kName, "k", compile);
        const auto second = cache.GetOrCompile(kName, "k", compile);

        ASSERT_TRUE(first && second);
        EXPECT_EQ(compiles, 2);
        EXPECT_FALSE(cache.HasFolder());
    }

    TEST(ShaderCacheTest, AnEntryThatCannotBeReplacedLeavesTheCacheInUse) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        int compiles = 0;
        const auto compile = [&]() -> std::expected<CompiledShader, String> {
            ++compiles;
            return MakeShader(kName, 64);
        };
        // A folder where the entry goes: the new file is written and the rename over it is refused
        MakeDirectory(folder.FileOf(kName, "k"));

        const auto result = cache.GetOrCompile(kName, "k", compile);

        ASSERT_TRUE(result);
        EXPECT_TRUE(cache.HasFolder());
        EXPECT_EQ(CountFiles(folder.Get()), 0u) << "a part file was left behind";

        ASSERT_TRUE(cache.GetOrCompile(kName, "other", compile));
        ASSERT_TRUE(cache.GetOrCompile(kName, "other", compile));
        EXPECT_EQ(compiles, 2);
    }

#if !defined(SDL_PLATFORM_WINDOWS)
    TEST(ShaderCacheTest, ASourceRewrittenDuringTheCompileLeavesNoEntry) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        CookTestTree tree;
        CacheFolder folder;
        tree.Write(0, "shaders/Tiny.slang", TinySource(false));
        WriteTinyBindings(tree, 0);
        ShaderCompileEnvironment environment = MakeEnvironment(tree);
        const Path source = tree.SourceConfig(0) / "shaders/Tiny.slang";
        // A compiler that saves the source again at every run but the one that asks its version
        const Path editing = tree.Root() / "slangc";
        WriteFile(editing, Format("#!/bin/sh\n[ \"$1\" = -version ] || printf '\\n// saved\\n' >> \"{}\"\nexec \"{}\" \"$@\"\n", source.View(), environment.tools.slangc));
        MakeExecutable(editing);
        const String real = environment.tools.slangc;
        environment.tools.slangc = String(editing.View());
        const auto request = MakeShaderCompileRequest(tree.Sources(), {}, kTinyDescriptor, environment);
        ASSERT_TRUE(request.has_value());
        ShaderCache cache(folder.Get());

        const auto edited = CompileShaderCached(&cache, kName, kTinyDescriptor, *request);
        const size_t entriesWhileEdited = CountFiles(folder.Get());
        ShaderCompileRequest still = *request;
        still.tools.slangc = real;
        const auto settled = CompileShaderCached(&cache, kName, kTinyDescriptor, still);

        ASSERT_TRUE(edited.has_value()) << edited.error().c_str();
        ASSERT_TRUE(settled.has_value()) << settled.error().c_str();
        EXPECT_EQ(entriesWhileEdited, 0u);
        EXPECT_EQ(CountFiles(folder.Get()), 1u);
    }
#endif

    TEST(ShaderCacheTest, ACacheWithNoFolderOrNoKeyCompilesEveryTime) {
        CacheFolder folder;
        int compiles = 0;
        const auto compile = [&]() -> std::expected<CompiledShader, String> {
            ++compiles;
            return MakeShader(kName, 64);
        };
        ShaderCache none;
        ShaderCache cache(folder.Get());

        static_cast<void>(none.GetOrCompile(kName, "k", compile));
        static_cast<void>(none.GetOrCompile(kName, "k", compile));
        static_cast<void>(cache.GetOrCompile(kName, "", compile));
        static_cast<void>(cache.GetOrCompile(kName, "", compile));
        static_cast<void>(cache.GetOrCompile("../Escape", "k", compile));

        EXPECT_EQ(compiles, 5);
        EXPECT_EQ(CountFiles(folder.Get()), 0u);
    }

    TEST(ShaderCacheTest, ClearRemovesTheEntries) {
        CacheFolder folder;
        ShaderCache cache(folder.Get());
        const auto compile = []() -> std::expected<CompiledShader, String> { return MakeShader(kName, 64); };
        ASSERT_TRUE(cache.GetOrCompile(kName, "a", compile));
        ASSERT_TRUE(cache.GetOrCompile(kName, "b", compile));
        ASSERT_EQ(CountFiles(folder.Get()), 2u);

        cache.Clear();

        EXPECT_EQ(CountFiles(folder.Get()), 0u);
    }

    TEST(ShaderCacheTest, TheToolVersionsComeFromTheTools) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const ShaderForm spirvOnly[] = {ShaderForm::VulkanSpirv};
        const ShaderForm withEs[] = {ShaderForm::VulkanSpirv, ShaderForm::GlslEs};

        const Optional<String> plain = QueryShaderToolVersions(*TestShaderTools(), spirvOnly);
        const Optional<String> both = QueryShaderToolVersions(*TestShaderTools(), withEs);

        ASSERT_TRUE(plain && both);
        EXPECT_NE(*plain, *both);
        EXPECT_EQ(QueryShaderToolVersions(*TestShaderTools(), spirvOnly), plain);
    }

    TEST(ShaderCacheTest, AToolThatDoesNotSayItsVersionMakesTheShaderUncacheable) {
        ShaderToolPaths tools;
        tools.slangc = String((TestTempDirectory("nosuchtool") / "slangc").View());
        const ShaderForm forms[] = {ShaderForm::VulkanSpirv};

        EXPECT_FALSE(QueryShaderToolVersions(tools, forms));
    }

}  // namespace BECore::Tests
