#include <BECore/File/File.h>
#include <BECore/Renderer/Shader/GlslEsProgram.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <algorithm>
#include <cctype>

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

        bool IsWordChar(char c) {
            return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
        }

        struct GlslToken {
            StringView text;
            uint32_t line = 1;
        };

        /// Words and single punctuation characters; spirv-cross writes no comments and no string literals
        Vector<GlslToken> Tokenize(StringView glsl) {
            Vector<GlslToken> tokens;
            uint32_t line = 1;
            for (size_t i = 0; i < glsl.size();) {
                if (std::isspace(static_cast<unsigned char>(glsl[i])) != 0) {
                    line += glsl[i] == '\n' ? 1u : 0u;
                    ++i;
                    continue;
                }
                size_t end = i + 1;
                while (IsWordChar(glsl[i]) && end < glsl.size() && IsWordChar(glsl[end])) {
                    ++end;
                }
                tokens.push_back({glsl.substr(i, end - i), line});
                i = end;
            }
            return tokens;
        }

        /// The index behind the bracket that closes the one at @p open, or the end of @p tokens
        size_t SkipBrackets(const Vector<GlslToken>& tokens, size_t open) {
            const StringView opening = tokens[open].text;
            const StringView closing = opening == "(" ? ")" : "}";
            int depth = 0;
            for (size_t i = open; i < tokens.size(); ++i) {
                depth += tokens[i].text == opening ? 1 : 0;
                depth -= tokens[i].text == closing ? 1 : 0;
                if (depth == 0) {
                    return i + 1;
                }
            }
            return tokens.size();
        }

        /// A call in [@p begin, @p end) of one of @p names
        bool Calls(const Vector<GlslToken>& tokens, size_t begin, size_t end, const Vector<StringView>& names) {
            for (size_t i = begin; i + 1 < end; ++i) {
                if (tokens[i + 1].text == "(" && std::find(names.begin(), names.end(), tokens[i].text) != names.end()) {
                    return true;
                }
            }
            return false;
        }

        /// What takes a derivative or an implicit level of detail: the built-ins and every function of the text that reaches one
        Vector<StringView> FindDerivativeCalls(const Vector<GlslToken>& tokens) {
            Vector<StringView> names = {"dFdx", "dFdy", "fwidth", "texture", "textureOffset", "textureProj", "textureProjOffset"};
            for (bool grown = true; grown;) {
                grown = false;
                for (size_t i = 0; i + 1 < tokens.size(); ++i) {
                    if (tokens[i].text == "{") {
                        i = SkipBrackets(tokens, i) - 1;
                        continue;
                    }
                    if (tokens[i + 1].text != "(") {
                        continue;
                    }
                    const size_t body = SkipBrackets(tokens, i + 1);
                    if (body < tokens.size() && tokens[body].text == "{" && std::find(names.begin(), names.end(), tokens[i].text) == names.end() &&
                        Calls(tokens, body, SkipBrackets(tokens, body), names)) {
                        names.push_back(tokens[i].text);
                        grown = true;
                    }
                }
            }
            return names;
        }

        /// The line of the first loop of @p glsl that holds `break` or `continue` together with a derivative or an implicit-LOD sample
        Optional<uint32_t> FindDerivativeInLeftLoop(StringView glsl) {
            const Vector<GlslToken> tokens = Tokenize(glsl);
            const Vector<StringView> derivatives = FindDerivativeCalls(tokens);
            for (size_t i = 0; i < tokens.size(); ++i) {
                const StringView word = tokens[i].text;
                size_t body = i + 1;
                if ((word == "for" || word == "while") && body < tokens.size() && tokens[body].text == "(") {
                    body = SkipBrackets(tokens, body);
                } else if (word != "do") {
                    continue;
                }
                if (body >= tokens.size() || tokens[body].text != "{") {
                    continue;
                }
                const size_t end = SkipBrackets(tokens, body);
                const bool left = std::any_of(tokens.begin() + body, tokens.begin() + end, [](const GlslToken& token) { return token.text == "break" || token.text == "continue"; });
                if (left && Calls(tokens, body, end, derivatives)) {
                    return tokens[i].line;
                }
            }
            return {};
        }

        Vector<String> ShippedFragmentShaders() {
            Vector<String> names;
            const auto walked = WalkDirectory(EngineShaderFolder().View(), WalkMode::Folder, [&](StringView file, FileKind kind) {
                if (kind == FileKind::File && file.ends_with(ShaderContent::kDescriptorExtension)) {
                    const StringView name = file.substr(0, file.size() - ShaderContent::kDescriptorExtension.size());
                    if (ShippedDescriptor(name).HasFragmentStage()) {
                        names.emplace_back(name);
                    }
                }
                return true;
            });
            EXPECT_TRUE(walked.has_value()) << "could not list the shader folder";
            std::sort(names.begin(), names.end());
            return names;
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
        for (const StringView name : {"Draw2D", "ShadowDepth3DInstanced", "EmptyFragment"}) {
            ShaderCompileRequest request = MakeEngineShaderRequest(ShippedDescriptor(name), work.PathOf("."));
            request.forms = {ShaderForm::GlslEs};
            const auto compiled = CompileShader(name, request);
            library.Add(Require(compiled));
        }

        for (const StringView name : {"Draw2D", "ShadowDepth3DInstanced"}) {
            const auto program = FindGlslEsProgram(library, PoolString::Intern(name));
            const GlslEsProgram& found = Require(program);
            ExpectEsText(found.vertex, name);
            ExpectEsText(found.fragment, name);
        }
    }

    TEST(ShaderGlslEsTest, TheLoopScanFindsDerivativesOnlyInLoopsThatAreLeftEarly) {
        for (const StringView hazard : {
                 "void main() { do { if (a) { break; } x = dFdx(v); } while(false); }",
                 "void main() { for (int i = 0; i < 8; i++) { if (a) { continue; } c += texture(s, uv); } }",
                 "void main() { while (true) { c = textureOffset(s, uv, o); break; } }",
                 "vec4 pick(vec2 uv) { return texture(s, uv); } vec4 twice() { return pick(uv); } void main() { for (;;) { c = twice(); break; } }",
             }) {
            EXPECT_TRUE(FindDerivativeInLeftLoop(hazard)) << String(hazard).c_str();
        }
        for (const StringView harmless : {
                 "void main() { x = dFdx(v); do { if (a) { break; } y = x; } while(false); z = texture(s, uv); }",
                 "void main() { for (int i = 0; i < 8; i++) { c += texture(s, uv); } }",
                 "void main() { for (;;) { c = textureLod(s, uv, 0.0) + textureGrad(s, uv, a, b) + texelFetch(s, p, 0); n = textureSize(s, 0); break; } }",
             }) {
            EXPECT_FALSE(FindDerivativeInLeftLoop(harmless)) << String(harmless).c_str();
        }
    }

    class ShaderGlslEsLoopTest : public ::testing::TestWithParam<String> {};

    // ANGLE's translation for Direct3D 11 gives 0 for a derivative and level 0 for a sample inside such a loop, which the software GL does not show
    TEST_P(ShaderGlslEsLoopTest, NoDerivativeInALoopThatIsLeftEarly) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const Path work = TestTempPath(Format("ShaderGlslEsLoopTest_{}", GetParam()));
        MakeEmptyDirectory(work);
        ShaderCompileRequest request = MakeEngineShaderRequest(ShippedDescriptor(GetParam()), String(work.View()));
        request.forms = {ShaderForm::GlslEs};
        const auto compiled = CompileShaderForms(request);
        RemoveDirectory(work);

        const ShaderBlobs& blobs = Require(compiled);
        const Vector<uint8_t>& vertex = Require(blobs.Find(ShaderForm::GlslEs, ShaderStage::Vertex));
        const Vector<uint8_t>& fragment = Require(blobs.Find(ShaderForm::GlslEs, ShaderStage::Fragment));
        const StringView fragmentText(reinterpret_cast<const char*>(fragment.data()), fragment.size());
        ExpectEsText(StringView(reinterpret_cast<const char*>(vertex.data()), vertex.size()), GetParam());
        ExpectEsText(fragmentText, GetParam());
        const auto line = FindDerivativeInLeftLoop(fragmentText);

        EXPECT_FALSE(line) << GetParam().c_str() << ": line " << line.value_or(0) << " of its GLSL ES fragment stage opens such a loop";
    }

    INSTANTIATE_TEST_SUITE_P(Shipped, ShaderGlslEsLoopTest, ::testing::ValuesIn(ShippedFragmentShaders()), [](const ::testing::TestParamInfo<String>& info) { return info.param.c_str(); });

}  // namespace BECore::Tests
