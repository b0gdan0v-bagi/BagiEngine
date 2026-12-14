#include <BECore/Renderer/Shader/GlslEsProgram.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        Vector<uint8_t> Bytes(StringView text) {
            return Vector<uint8_t>(text.begin(), text.end());
        }

        CompiledShader MakeShader(StringView name, bool fragmentStage) {
            CompiledShader shader;
            shader.name = String(name);
            shader.reflection.frameConstantsSize = 64;
            shader.reflection.vertexLocations = {0, 1};
            shader.reflection.fragmentStage = fragmentStage;
            return shader;
        }

        void SetGlslEs(CompiledShader& shader, StringView vertex, Optional<StringView> fragment) {
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, Bytes(vertex));
            if (fragment) {
                shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, Bytes(*fragment));
            }
        }

        CompiledShader MakeEmptyFragment() {
            CompiledShader shader = MakeShader("EmptyFragment", true);
            SetGlslEs(shader, "void main() {}", "void empty() {}");
            return shader;
        }

        void ExpectEsText(StringView text, StringView what) {
            EXPECT_TRUE(text.starts_with("#version 300 es")) << String(what).c_str();
        }

    }  // namespace

    TEST(ShaderGlslEsTest, AProgramHasBothStagesWholeAndNotTerminated) {
        ShaderLibrary library;
        CompiledShader lit = MakeShader("Lit", true);
        SetGlslEs(lit, "void vs() {}", "void fs() {}");
        library.Add(std::move(lit));

        const auto program = FindGlslEsProgram(library, "Lit"_intern);

        const GlslEsProgram& found = Require(program);
        EXPECT_EQ(found.vertex, "void vs() {}");
        EXPECT_EQ(found.fragment, "void fs() {}");
        EXPECT_EQ(found.declared.frameConstantsSize, 64u);
        EXPECT_EQ(found.declared.vertexLocations.size(), 2u);
        const CompiledShader& stored = Require(library.Find("Lit"_intern));
        EXPECT_EQ(found.vertex.data(), reinterpret_cast<const char*>(stored.blobs.Find(ShaderForm::GlslEs, ShaderStage::Vertex)->data()));
        EXPECT_EQ(found.vertex.size(), stored.blobs.Find(ShaderForm::GlslEs, ShaderStage::Vertex)->size());
    }

    TEST(ShaderGlslEsTest, ADepthOnlyShaderTakesTheFragmentOfEmptyFragment) {
        ShaderLibrary library;
        CompiledShader shadow = MakeShader("Shadow", false);
        SetGlslEs(shadow, "void shadowVs() {}", {});
        library.Add(std::move(shadow));
        library.Add(MakeEmptyFragment());

        const auto program = FindGlslEsProgram(library, "Shadow"_intern);

        const GlslEsProgram& found = Require(program);
        EXPECT_EQ(found.vertex, "void shadowVs() {}");
        EXPECT_EQ(found.fragment, "void empty() {}");
        EXPECT_FALSE(found.declared.fragmentStage);
    }

    TEST(ShaderGlslEsTest, ADepthOnlyShaderWithoutEmptyFragmentIsRefusedAndLogged) {
        ShaderLibrary library;
        CompiledShader shadow = MakeShader("Shadow", false);
        SetGlslEs(shadow, "void shadowVs() {}", {});
        library.Add(std::move(shadow));
        LogRecorder log;

        EXPECT_FALSE(FindGlslEsProgram(library, "Shadow"_intern));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Shadow", "GlslEs Fragment"}), 1u);
    }

    TEST(ShaderGlslEsTest, AShaderOfAnotherFormOnlyIsRefusedAndLoggedOnce) {
        ShaderLibrary library;
        CompiledShader desktop = MakeShader("Desktop", true);
        desktop.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {1, 2, 3, 4});
        desktop.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Fragment, {5, 6});
        library.Add(std::move(desktop));
        LogRecorder log;

        EXPECT_FALSE(FindGlslEsProgram(library, "Desktop"_intern));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Desktop", "GlslEs Vertex"}), 1u);
    }

    TEST(ShaderGlslEsTest, AMissingOrEmptyFragmentIsRefused) {
        ShaderLibrary library;
        CompiledShader lacking = MakeShader("NoFragment", true);
        SetGlslEs(lacking, "void vs() {}", {});
        library.Add(std::move(lacking));
        CompiledShader empty = MakeShader("EmptyText", true);
        SetGlslEs(empty, "void vs() {}", "");
        library.Add(std::move(empty));
        LogRecorder log;

        EXPECT_FALSE(FindGlslEsProgram(library, "NoFragment"_intern));
        EXPECT_FALSE(FindGlslEsProgram(library, "EmptyText"_intern));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"GlslEs Fragment"}), 2u);
    }

    TEST(ShaderGlslEsTest, AnUnknownShaderIsNothingAndSaysNothing) {
        ShaderLibrary library;
        LogRecorder log;

        EXPECT_FALSE(FindGlslEsProgram(library, "NotThere"_intern));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"NotThere"}), 0u);
    }

    TEST(ShaderGlslEsTest, CookedShadersGiveEsSources) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderGlslEsTest");
        ShaderLibrary library;
        for (const StringView name : {"Draw2D", "Lit3D", "ShadowDepth3D", "EmptyFragment", "SpriteFlash", "SpriteOutline", "SpriteDissolve", "SpriteGrayscale"}) {
            ShaderCompileRequest request = MakeEngineShaderRequest(ShippedDescriptor(name), work.PathOf("."));
            request.forms = {ShaderForm::GlslEs};
            const auto compiled = CompileShader(name, request);
            library.Add(Require(compiled));
        }

        for (const StringView name : {"Draw2D", "Lit3D", "ShadowDepth3D", "SpriteFlash", "SpriteOutline", "SpriteDissolve", "SpriteGrayscale"}) {
            const auto program = FindGlslEsProgram(library, PoolString::Intern(name));
            const GlslEsProgram& found = Require(program);
            ExpectEsText(found.vertex, name);
            ExpectEsText(found.fragment, name);
        }
    }

}  // namespace BECore::Tests
