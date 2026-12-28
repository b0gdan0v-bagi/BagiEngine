#include <Common/Gpu2DMaterialCases.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuMaterialCases.h>
#include <WebGl/WebGlTestSupport.h>

// The page has no shader tool, so the shaders of the material cases are given to the library as a cook would give them

namespace BECore::Tests::GpuBackend {

    namespace {

        // The GLSL ES form of `Gpu2DMaterial::kSource`: `slangc` with BAGI_UNIFORM_DRAW, then `spirv-cross` with the flags of a cook
        constexpr StringView kSpriteVertex = R"glsl(#version 300 es

layout(std140) uniform FrameConstants_std140
{
    layout(row_major) mat4 projection;
    vec4 options;
} frame;

layout(location = 0) in vec2 input_position;
layout(location = 1) in vec4 input_color;
layout(location = 2) in vec2 input_uv;
layout(location = 3) in vec4 input_bounds;
layout(location = 4) in vec4 input_values;
out vec4 bagiVarying0;
out vec2 bagiVarying1;
flat out vec4 bagiVarying2;
flat out vec4 bagiVarying3;

highp mat4 spvWorkaroundRowMajor(highp mat4 wrap) { return wrap; }
mediump mat4 spvWorkaroundRowMajorMP(mediump mat4 wrap) { return wrap; }

void main()
{
    vec4 _130 = vec4(input_position, 0.0, 1.0) * spvWorkaroundRowMajor(frame.projection);
    vec3 _13;
    if (frame.options.x != 0.0)
    {
        vec3 _122 = input_color.xyz * vec3(0.077399380505084991455078125);
        vec3 _127 = pow((input_color.xyz + vec3(0.054999999701976776123046875)) * vec3(0.947867333889007568359375), vec3(2.400000095367431640625));
        bvec3 _128 = lessThanEqual(input_color.xyz, vec3(0.040449999272823333740234375));
        _13 = vec3(_128.x ? _122.x : _127.x, _128.y ? _122.y : _127.y, _128.z ? _122.z : _127.z);
    }
    else
    {
        _13 = input_color.xyz;
    }
    gl_Position = _130;
    bagiVarying0 = vec4(_13, input_color.w);
    bagiVarying1 = input_uv;
    bagiVarying2 = input_bounds;
    bagiVarying3 = input_values;
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    gl_Position.y = -gl_Position.y;
}
)glsl";

        constexpr StringView kSpriteFragment = R"glsl(#version 300 es
precision mediump float;
precision highp int;

layout(std140) uniform DrawConstants_std140
{
    highp vec4 color;
    highp float showPictureUv;
} draw;

uniform highp sampler2D sprite;
uniform highp sampler2D pattern;

in highp vec4 bagiVarying0;
in highp vec2 bagiVarying1;
flat in highp vec4 bagiVarying2;
flat in highp vec4 bagiVarying3;
layout(location = 0) out highp vec4 entryPointParam_fsMain;

void main()
{
    highp vec2 _196 = (bagiVarying1 - bagiVarying2.xy) / max(bagiVarying2.zw - bagiVarying2.xy, vec2(9.9999999747524270787835121154785e-07));
    highp vec2 _61 = bagiVarying1 + vec2(bagiVarying3.y, 0.0);
    uvec2 _205 = uvec2(textureSize(sprite, 0));
    highp vec2 _221 = min(vec2(0.5) / vec2(float(_205.x), float(_205.y)), (bagiVarying2.zw - bagiVarying2.xy) * 0.5);
    highp vec4 _226 = texture(sprite, clamp(_61, bagiVarying2.xy + _221, bagiVarying2.zw - _221));
    bool _199;
    if (all(greaterThanEqual(_61, bagiVarying2.xy)))
    {
        _199 = all(lessThanEqual(_61, bagiVarying2.zw));
    }
    else
    {
        _199 = false;
    }
    highp float _200;
    if (_199)
    {
        _200 = _226.w;
    }
    else
    {
        _200 = 0.0;
    }
    highp vec4 _sampled = texture(pattern, _196);
    highp vec4 plain = ((vec4(_226.xyz, _200) * bagiVarying0) * _sampled) * draw.color;
    highp vec3 _14;
    if (draw.showPictureUv != 0.0)
    {
        _14 = vec3(_196, 0.0);
    }
    else
    {
        _14 = mix(plain.xyz, vec3(1.0), vec3(clamp(bagiVarying3.x, 0.0, 1.0)));
    }
    entryPointParam_fsMain = vec4(_14, plain.w);
}
)glsl";

        // The GLSL ES form of `GpuMaterial::kSource`: `slangc` with BAGI_UNIFORM_DRAW, then `spirv-cross` with the flags of a cook
        constexpr StringView kFlatVertex = R"glsl(#version 300 es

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

        constexpr StringView kFlatFragment = R"glsl(#version 300 es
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

        CompiledShader MakeGameSprite() {
            CompiledShader shader;
            shader.name = String(Gpu2DMaterial::kShader);
            shader.reflection.frameConstantsSize = sizeof(Draw2DConstants);
            shader.reflection.drawConstantsSize = 2 * kConstantsAlignment;
            shader.reflection.vertexLocations = {kDraw2DPositionLocation, kDraw2DColorLocation, kDraw2DUvLocation, kSprite2DBoundsLocation, kSprite2DValuesLocation};
            shader.reflection.textureSlots = 2;
            shader.reflection.textureNames = {"sprite", "pattern"};
            shader.reflection.parameters = {{.name = "color", .offset = 0, .components = 4, .defaultValue = {1.0f, 1.0f, 1.0f, 1.0f}, .color = true},
                                            {.name = "showPictureUv", .offset = kConstantsAlignment, .components = 1}};
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, BytesOfText(kSpriteVertex));
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, BytesOfText(kSpriteFragment));
            return shader;
        }

        CompiledShader MakeGameFlat() {
            CompiledShader shader;
            shader.name = String(GpuMaterial::kShader);
            shader.reflection.frameConstantsSize = sizeof(FrameConstants);
            shader.reflection.drawConstantsSize = 2 * kConstantsAlignment;
            shader.reflection.vertexLocations = {0, 2, 3, 4, 5, 6};
            shader.reflection.textureSlots = 2;
            shader.reflection.textureNames = {"baseColor", "pattern"};
            shader.reflection.parameters = {{.name = "color", .offset = 0, .components = 4, .defaultValue = {1.0f, 1.0f, 1.0f, 1.0f}, .color = true},
                                            {.name = "size", .offset = kConstantsAlignment, .components = 1, .defaultValue = {1.0f}}};
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, BytesOfText(kFlatVertex));
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, BytesOfText(kFlatFragment));
            return shader;
        }

    }  // namespace

    Optional<CompiledShader> CookedShader(StringView name) {
        if (name == GpuMaterial::kShader) {
            return MakeGameFlat();
        }
        if (name == Gpu2DMaterial::kShader) {
            return MakeGameSprite();
        }
        return {};
    }

}  // namespace BECore::Tests::GpuBackend
