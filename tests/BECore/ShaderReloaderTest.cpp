#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/ShaderReloader.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    namespace {

        /// A source whose frame block has @p matrices matrices, so a build says in its reflection which text it was made of
        String SourceWithFrameBlock(uint32_t matrices) {
            const String source = TinySource(false);
            const StringView text = source;
            const StringView declared = "float4x4 projection;";
            const size_t start = text.find(declared);
            String members(declared);
            for (uint32_t i = 1; i < matrices; ++i) {
                members += Format(" float4x4 extra{};", i);
            }
            return Format("{}{}{}", text.substr(0, start), members, text.substr(start + declared.size()));
        }

        constexpr uint32_t kMatrixBytes = 64;

        /// A layer with the Tiny shader, a library over it, and a watcher over a fake backend the reloader listens to
        struct ReloadTree {
            explicit ReloadTree(ShaderReplacementRefusal refusal = {}) : watcher(tree.Sources()), reloader(library, std::move(refusal)) {
                tree.Write(0, "shaders/Tiny.shader", kTinyDescriptor);
                tree.Write(0, "shaders/Tiny.slang", TinySource(false));
                WriteTinyBindings(tree, 0);
                Vector<String> findings;
                library.Index(tree.Sources(), nullptr, MakeEnvironment(tree), findings);
                watcher.Start(backend);
                reloader.StartWatching(watcher);
            }

            /// Writes @p text as the Tiny source and delivers the change: two updates of the watcher, the second past the settle window
            void Save(StringView text) {
                tree.Write(0, "shaders/Tiny.slang", text);
                backend->Emit(tree.SourceConfig(0) / "shaders/Tiny.slang");
                clock += 1.0;
                watcher.Update(clock);
                clock += 1.0;
                watcher.Update(clock);
            }

            /// Updates the reloader until nothing waits and nothing runs; whether that came in time
            bool Drain() {
                return WaitUntil([&] {
                    reloader.Update();
                    return !reloader.IsBusy();
                });
            }

            uint32_t FrameBytes() {
                return Require(library.Find("Tiny"_intern)).reflection.frameConstantsSize;
            }

            CookTestTree tree;
            ShaderLibrary library;
            FileWatcher watcher;
            IntrusivePtr<FakeFileWatchBackend> backend = New<FakeFileWatchBackend>();
            ShaderReloader reloader;
            double clock = 0.0;
        };

    }  // namespace

    TEST(ShaderReloaderTest, ASavedSourceReplacesTheShaderAndABrokenOneKeepsIt) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ReloadTree reload;
        ASSERT_NE(reload.library.Resolve("Tiny"_intern), nullptr);

        reload.Save(SourceWithFrameBlock(2));
        ASSERT_TRUE(reload.Drain());

        EXPECT_EQ(reload.FrameBytes(), 2 * kMatrixBytes);
        EXPECT_TRUE(reload.library.GetProblems().empty());

        reload.Save("this is not slang");
        ASSERT_TRUE(reload.Drain());

        EXPECT_EQ(reload.FrameBytes(), 2 * kMatrixBytes);
        ASSERT_EQ(reload.library.GetProblems().size(), 1u);
        EXPECT_EQ(reload.library.GetProblems().front().id, "Tiny"_intern);
    }

    TEST(ShaderReloaderTest, ASaveBeforeTheBatchIsAppliedEndsWithTheLastText) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ReloadTree reload;
        ASSERT_NE(reload.library.Resolve("Tiny"_intern), nullptr);
        // Whether the first batch is done by the second update or still runs, its text is not the one on disk any more
        reload.Save(SourceWithFrameBlock(2));
        reload.reloader.Update();
        reload.Save(SourceWithFrameBlock(3));
        reload.reloader.Update();

        ASSERT_TRUE(reload.Drain());

        EXPECT_EQ(reload.FrameBytes(), 3 * kMatrixBytes);
        EXPECT_EQ(reload.library.GetRevision(), 1u) << "the build of the text that had changed again is not taken";
    }

    TEST(ShaderReloaderTest, ARefusedBuildIsAProblemAndTheShaderStays) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ReloadTree reload([](ShaderId, const CompiledShader&, const CompiledShader&) { return Optional<String>("no room for it"); });
        ASSERT_NE(reload.library.Resolve("Tiny"_intern), nullptr);

        reload.Save(SourceWithFrameBlock(2));
        ASSERT_TRUE(reload.Drain());

        EXPECT_EQ(reload.FrameBytes(), kMatrixBytes);
        ASSERT_EQ(reload.library.GetProblems().size(), 1u);
        EXPECT_NE(reload.library.GetProblems().front().findings.front().find("the last good shader stays: no room for it"), String::npos);
    }

    TEST(ShaderReloaderTest, StopWithABatchRunningDropsItAndTheWatch) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        ReloadTree reload;
        ASSERT_NE(reload.library.Resolve("Tiny"_intern), nullptr);
        reload.Save(SourceWithFrameBlock(2));
        reload.reloader.Update();
        ASSERT_TRUE(reload.reloader.IsBusy());

        reload.reloader.Stop();
        reload.Save(SourceWithFrameBlock(3));
        reload.reloader.Update();

        EXPECT_FALSE(reload.reloader.IsBusy());
        EXPECT_EQ(reload.library.GetRevision(), 0u);
        EXPECT_TRUE(reload.library.GetProblems().empty());
    }

}  // namespace BECore::Tests
