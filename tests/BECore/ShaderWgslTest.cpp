#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/WgslProgram.h>
#include <BECore/Renderer/Shader/WgslRewrite.h>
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

    // As slangc writes an entry: the inputs as a struct or one by one, built-ins among them; the output struct keeps its numbers
    TEST(ShaderWgslTest, TheVertexInputsTakeTheDeclaredLocationsInTheirOrder) {
        constexpr StringView kWgsl = R"wgsl(struct Output_0
{
    @location(0) color_0 : vec4<f32>,
};
struct vertexInput_0
{
    @location(0) position_0 : vec2<f32>,
    @location(3) color_1 : vec4<f32>,
};
@vertex
fn vsMain( _S1 : vertexInput_0, @builtin(vertex_index) index_0 : u32, @location(1) bounds_0 : vec4<f32>) -> Output_0
{
}
)wgsl";
        const Array<uint32_t, 3> locations{7, 11, 2};

        const auto placed = SetWgslVertexLocations(kWgsl, {locations.data(), locations.size()});

        const String& text = Require(placed);
        EXPECT_NE(text.find("@location(0) color_0"), String::npos) << text.c_str();
        EXPECT_NE(text.find("@location(7) position_0"), String::npos) << text.c_str();
        EXPECT_NE(text.find("@location(11) color_1"), String::npos) << text.c_str();
        EXPECT_NE(text.find("@location(2) bounds_0"), String::npos) << text.c_str();
        EXPECT_FALSE(SetWgslVertexLocations(kWgsl, {locations.data(), 2}));
    }

    TEST(ShaderWgslTest, AMemberThatIsNoLocationLosesItsInterpolation) {
        constexpr StringView kWgsl = R"wgsl(struct Copy_0
{
    @interpolate(flat)  bounds_0 : vec4<f32>,
};
struct pixelInput_0
{
    @interpolate(flat) @location(1) bounds_1 : vec4<f32>,
};
)wgsl";

        const String text = DropWgslStrayInterpolation(kWgsl);

        EXPECT_NE(text.find("    bounds_0"), String::npos) << text.c_str();
        EXPECT_NE(text.find("@interpolate(flat) @location(1) bounds_1"), String::npos) << text.c_str();
    }

}  // namespace BECore::Tests
