#include <Common/GpuMaterialCases.h>
#include <WebGl/WebGlTestSupport.h>

// The page has no shader tool, so the shader of the case is given to the library as a cook would give it

namespace BECore::Tests {

    namespace {

        // The GLSL ES form of `GpuMaterial::kSource`: `slangc` with BAGI_UNIFORM_DRAW, then `spirv-cross` with the flags of a cook
        constexpr StringView kVertex = R"glsl(#version 300 es

layout(std140) uniform DrawConstants_std140
{
    vec4 color;
    float size;
} draw;

layout(std140) uniform FrameConstants_std140
{
    layout(row_major) mat4 viewProjection;
    vec4 lightDirection;
    vec4 lightColor;
    vec4 ambientColor;
} frame;

layout(location = 0) in vec3 input_position;
layout(location = 3) in vec4 input_model0;
layout(location = 4) in vec4 input_model1;
layout(location = 5) in vec4 input_model2;
layout(location = 6) in vec4 input_model3;
layout(location = 2) in vec2 input_uv;
out vec2 bagiVarying0;

highp mat4 spvWorkaroundRowMajor(highp mat4 wrap) { return wrap; }
mediump mat4 spvWorkaroundRowMajorMP(mediump mat4 wrap) { return wrap; }

void main()
{
    vec3 position = input_position * draw.size;
    gl_Position = ((((input_model0 * position.x) + (input_model1 * position.y)) + (input_model2 * position.z)) + input_model3) * spvWorkaroundRowMajor(frame.viewProjection);
    bagiVarying0 = input_uv;
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    gl_Position.y = -gl_Position.y;
}
)glsl";

        constexpr StringView kFragment = R"glsl(#version 300 es
precision mediump float;
precision highp int;

layout(std140) uniform DrawConstants_std140
{
    highp vec4 color;
    highp float size;
} draw;

uniform highp sampler2D baseColor;
uniform highp sampler2D pattern;

in highp vec2 bagiVarying0;
layout(location = 0) out highp vec4 entryPointParam_fsMain;

void main()
{
    entryPointParam_fsMain = vec4((draw.color.xyz * texture(baseColor, bagiVarying0).xyz) * texture(pattern, bagiVarying0).xyz, draw.color.w);
}
)glsl";

        Vector<uint8_t> BytesOfText(StringView text) {
            return {text.begin(), text.end()};
        }

        CompiledShader MakeGameFlat() {
            CompiledShader shader;
            shader.name = "GameFlat";
            shader.reflection.frameConstantsSize = sizeof(FrameConstants);
            shader.reflection.drawConstantsSize = 2 * kConstantsAlignment;
            shader.reflection.vertexLocations = {0, 2, 3, 4, 5, 6};
            shader.reflection.textureSlots = 2;
            shader.reflection.textureNames = {"baseColor", "pattern"};
            shader.reflection.parameters = {{.name = "color", .offset = 0, .components = 4, .defaultValue = {1.0f, 1.0f, 1.0f, 1.0f}, .color = true},
                                            {.name = "size", .offset = kConstantsAlignment, .components = 1, .defaultValue = {1.0f}}};
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, BytesOfText(kVertex));
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, BytesOfText(kFragment));
            return shader;
        }

    }  // namespace

    TEST(WebGlMaterialTest, AGameMaterialDrawsWithItsShaderAndValues) {
        WithWebGlBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGlRendererBackend& backend) {
            CoreManager::GetShaderLibrary().Add(MakeGameFlat());
            GpuMaterial::ExpectAMaterialOfGameFlatToDraw(backend);
        });
    }

}  // namespace BECore::Tests
