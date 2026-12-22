#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/WgslProgram.h>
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

    }  // namespace

    TEST(ShaderWgslTest, AProgramHasTheModulesOfItsStagesAndNoStandInForAMissingStage) {
        ShaderLibrary library;
        CompiledShader lit = MakeShader("Lit", true);
        lit.blobs.Set(ShaderForm::Wgsl, ShaderStage::Vertex, Bytes("fn vs() {}"));
        lit.blobs.Set(ShaderForm::Wgsl, ShaderStage::Fragment, Bytes("fn fs() {}"));
        library.Add(std::move(lit));
        CompiledShader shadow = MakeShader("Shadow", false);
        shadow.blobs.Set(ShaderForm::Wgsl, ShaderStage::Vertex, Bytes("fn shadow() {}"));
        library.Add(std::move(shadow));

        const auto litProgram = FindWgslProgram(library, "Lit"_intern);
        const auto shadowProgram = FindWgslProgram(library, "Shadow"_intern);

        EXPECT_EQ(Require(litProgram).vertex, "fn vs() {}");
        EXPECT_EQ(litProgram->fragment, "fn fs() {}");
        EXPECT_EQ(litProgram->declared.vertexLocations.size(), 2u);
        EXPECT_EQ(Require(shadowProgram).vertex, "fn shadow() {}");
        EXPECT_TRUE(shadowProgram->fragment.empty());
    }

    TEST(ShaderWgslTest, AShaderWithoutTheBlobOfAStageItHasIsRefusedAndLoggedOnce) {
        ShaderLibrary library;
        CompiledShader desktop = MakeShader("Desktop", true);
        desktop.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {1, 2, 3, 4});
        library.Add(std::move(desktop));
        CompiledShader half = MakeShader("Half", true);
        half.blobs.Set(ShaderForm::Wgsl, ShaderStage::Vertex, Bytes("fn vs() {}"));
        library.Add(std::move(half));
        LogRecorder log;

        EXPECT_FALSE(FindWgslProgram(library, "Desktop"_intern));
        EXPECT_FALSE(FindWgslProgram(library, "Half"_intern));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Desktop", "Wgsl Vertex"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Half", "Wgsl Fragment"}), 1u);
    }

}  // namespace BECore::Tests
