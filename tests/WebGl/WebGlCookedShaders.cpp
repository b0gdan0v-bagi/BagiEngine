#include <Common/Gpu2DMaterialCases.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuMaterialCases.h>
#include <Common/GpuSingleDraw.h>
#include <WebGl/WebGlTestSupport.h>

// The page has no shader tool, so the shaders of the material cases and of GpuSingleDraw.h are given to the library as a cook would give them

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

        // The GLSL ES form of `GpuSingleDraw::kSource`: `slangc` with BAGI_UNIFORM_DRAW, then `spirv-cross` with the flags of a cook
        constexpr StringView kSingleLitVertex = R"glsl(#version 300 es

struct FrameConstants_std140
{
    mat4 viewProjection;
    vec4 lightDirection;
    vec4 lightColor;
    vec4 ambientColor;
};

layout(std140) uniform DrawConstants_std140
{
    layout(row_major) mat4 model;
    vec4 tint;
} draw;

layout(std140) uniform FrameBlock_std140
{
    layout(row_major) FrameConstants_std140 lit;
} frame;

layout(location = 0) in vec3 input_position;
layout(location = 1) in vec3 input_normal;
layout(location = 2) in vec2 input_uv;
out vec3 bagiVarying0;
out vec2 bagiVarying1;

highp mat4 spvWorkaroundRowMajor(highp mat4 wrap) { return wrap; }
mediump mat4 spvWorkaroundRowMajorMP(mediump mat4 wrap) { return wrap; }

void main()
{
    gl_Position = (vec4(input_position, 1.0) * spvWorkaroundRowMajor(draw.model)) * spvWorkaroundRowMajor(frame.lit.viewProjection);
    bagiVarying0 = (vec4(input_normal, 0.0) * spvWorkaroundRowMajor(draw.model)).xyz;
    bagiVarying1 = input_uv;
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    gl_Position.y = -gl_Position.y;
}
)glsl";

        constexpr StringView kSingleLitFragment = R"glsl(#version 300 es
precision mediump float;
precision highp int;

struct FrameConstants_std140
{
    highp mat4 viewProjection;
    highp vec4 lightDirection;
    highp vec4 lightColor;
    highp vec4 ambientColor;
};

layout(std140) uniform DrawConstants_std140
{
    layout(row_major) highp mat4 model;
    highp vec4 tint;
} draw;

layout(std140) uniform FrameBlock_std140
{
    layout(row_major) FrameConstants_std140 lit;
} frame;

uniform highp sampler2D baseColor;

in highp vec2 bagiVarying1;
in highp vec3 bagiVarying0;
layout(location = 0) out highp vec4 entryPointParam_fsMain;

void main()
{
    highp vec4 _sampled = texture(baseColor, bagiVarying1);
    entryPointParam_fsMain = vec4(min((_sampled.xyz * draw.tint.xyz) * (frame.lit.ambientColor.xyz + (frame.lit.lightColor.xyz * max(0.0, dot(bagiVarying0 / vec3(sqrt(max(dot(bagiVarying0, bagiVarying0), 9.9999999600419720025001879548654e-13))), frame.lit.lightDirection.xyz)))), vec3(64000.0)), _sampled.w * draw.tint.w);
}
)glsl";

        // The GLSL ES form of `GpuSingleDraw::kSource` with SHADOWED: `slangc` with BAGI_UNIFORM_DRAW, then `spirv-cross` with the flags of a cook
        constexpr StringView kSingleShadowedLitVertex = R"glsl(#version 300 es

struct FrameConstants_std140
{
    mat4 viewProjection;
    vec4 lightDirection;
    vec4 lightColor;
    vec4 ambientColor;
};

layout(std140) uniform DrawConstants_std140
{
    layout(row_major) mat4 model;
    vec4 tint;
} draw;

layout(std140) uniform FrameBlock_std140
{
    layout(row_major) FrameConstants_std140 lit;
    layout(row_major) mat4 lightViewProjection;
    vec4 shadowParams;
} frame;

layout(location = 0) in vec3 input_position;
layout(location = 1) in vec3 input_normal;
layout(location = 2) in vec2 input_uv;
out vec3 bagiVarying0;
out vec2 bagiVarying1;
out vec4 bagiVarying2;

highp mat4 spvWorkaroundRowMajor(highp mat4 wrap) { return wrap; }
mediump mat4 spvWorkaroundRowMajorMP(mediump mat4 wrap) { return wrap; }

void main()
{
    vec4 _28 = vec4(input_position, 1.0) * spvWorkaroundRowMajor(draw.model);
    gl_Position = _28 * spvWorkaroundRowMajor(frame.lit.viewProjection);
    bagiVarying0 = (vec4(input_normal, 0.0) * spvWorkaroundRowMajor(draw.model)).xyz;
    bagiVarying1 = input_uv;
    bagiVarying2 = _28 * spvWorkaroundRowMajor(frame.lightViewProjection);
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    gl_Position.y = -gl_Position.y;
}
)glsl";

        constexpr StringView kSingleShadowedLitFragment = R"glsl(#version 300 es
precision mediump float;
precision highp int;

struct FrameConstants_std140
{
    highp mat4 viewProjection;
    highp vec4 lightDirection;
    highp vec4 lightColor;
    highp vec4 ambientColor;
};

layout(std140) uniform DrawConstants_std140
{
    layout(row_major) highp mat4 model;
    highp vec4 tint;
} draw;

layout(std140) uniform FrameBlock_std140
{
    layout(row_major) FrameConstants_std140 lit;
    layout(row_major) highp mat4 lightViewProjection;
    highp vec4 shadowParams;
} frame;

uniform highp sampler2D baseColor;
uniform highp sampler2D shadowMap;

in highp vec2 bagiVarying1;
in highp vec3 bagiVarying0;
in highp vec4 bagiVarying2;
layout(location = 0) out highp vec4 entryPointParam_fsMain;

void main()
{
    highp vec4 _sampled = texture(baseColor, bagiVarying1);
    highp vec3 _322 = bagiVarying0 / vec3(sqrt(max(dot(bagiVarying0, bagiVarying0), 9.9999999600419720025001879548654e-13)));
    highp float _58 = max(0.0, dot(_322, frame.lit.lightDirection.xyz));
    highp vec3 _330 = bagiVarying2.xyz / vec3(bagiVarying2.w);
    highp vec2 _368 = vec2(0.5 + (_330.x * 0.5), 0.5 - (_330.y * 0.5));
    bool _323;
    if (all(greaterThanEqual(_368, vec2(0.0))))
    {
        _323 = all(lessThanEqual(_368, vec2(1.0)));
    }
    else
    {
        _323 = false;
    }
    if (_323)
    {
        _323 = _330.z <= 1.0;
    }
    else
    {
        _323 = false;
    }
    highp float _324;
    if (_323)
    {
        highp vec2 _352 = vec2(frame.shadowParams.x);
        highp float _379 = _330.z - (frame.shadowParams.y * clamp(sqrt(max(0.0, 1.0 - (_58 * _58))) / max(_58, 9.9999997473787516355514526367188e-05), 1.0, 4.0));
        highp vec2 _388 = (_368 / _352) - vec2(0.5);
        highp vec2 _389 = floor(_388);
        highp vec2 _390 = _388 - _389;
        int _380 = -1;
        highp float _381 = 0.0;
        highp float _383;
        highp float _448;
        highp float _461;
        for (;;)
        {
            if (!(_380 <= 2))
            {
                break;
            }
            highp float _399 = _390.y;
            if (_380 == (-1))
            {
                _448 = 1.0 - _399;
            }
            else
            {
                if (_380 == 2)
                {
                    _448 = _399;
                }
                else
                {
                    _448 = 1.0;
                }
            }
            int _382 = -1;
            for (;;)
            {
                if (!(_382 <= 2))
                {
                    break;
                }
                if (_379 <= textureLod(shadowMap, ((_389 + vec2(float(_382), float(_380))) + vec2(0.5)) * _352, 0.0).x)
                {
                    highp float _426 = _390.x;
                    if (_382 == (-1))
                    {
                        _461 = 1.0 - _426;
                    }
                    else
                    {
                        if (_382 == 2)
                        {
                            _461 = _426;
                        }
                        else
                        {
                            _461 = 1.0;
                        }
                    }
                    _383 = _448 * _461;
                }
                else
                {
                    _383 = 0.0;
                }
                _382++;
                _381 += _383;
                continue;
            }
            _380++;
            continue;
        }
        _324 = _381 * 0.111111111938953399658203125;
    }
    else
    {
        _324 = 1.0;
    }
    entryPointParam_fsMain = vec4(min((_sampled.xyz * draw.tint.xyz) * (frame.lit.ambientColor.xyz + ((frame.lit.lightColor.xyz * max(0.0, dot(_322, frame.lit.lightDirection.xyz))) * _324)), vec3(64000.0)), _sampled.w * draw.tint.w);
}
)glsl";

        // The GLSL ES form of `GpuSingleDraw::kSource` with DEPTH_ONLY: `slangc` with BAGI_UNIFORM_DRAW, then `spirv-cross` with the flags of a cook
        constexpr StringView kSingleShadowDepthVertex = R"glsl(#version 300 es

layout(std140) uniform DrawConstants_std140
{
    layout(row_major) mat4 model;
    vec4 tint;
} draw;

layout(std140) uniform ShadowPassConstants_std140
{
    layout(row_major) mat4 lightViewProjection;
} frame;

layout(location = 0) in vec3 input_position;

highp mat4 spvWorkaroundRowMajor(highp mat4 wrap) { return wrap; }
mediump mat4 spvWorkaroundRowMajorMP(mediump mat4 wrap) { return wrap; }

void main()
{
    gl_Position = (vec4(input_position, 1.0) * spvWorkaroundRowMajor(draw.model)) * spvWorkaroundRowMajor(frame.lightViewProjection);
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    gl_Position.y = -gl_Position.y;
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

        CompiledShader MakeSingleLit() {
            CompiledShader shader;
            shader.name = String(GpuSingleDraw::Shaders().lit.ToStringView());
            shader.reflection.frameConstantsSize = sizeof(FrameConstants);
            shader.reflection.drawConstantsSize = sizeof(GpuSingleDraw::SingleDrawConstants);
            shader.reflection.vertexLocations = {0, 1, 2};
            shader.reflection.textureSlots = 1;
            shader.reflection.textureNames = {"baseColor"};
            shader.reflection.parameters = {{.name = "tint", .offset = offsetof(GpuSingleDraw::SingleDrawConstants, tint), .components = 4}};
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, BytesOfText(kSingleLitVertex));
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, BytesOfText(kSingleLitFragment));
            return shader;
        }

        CompiledShader MakeSingleShadowedLit() {
            CompiledShader shader;
            shader.name = String(GpuSingleDraw::Shaders().shadowedLit.ToStringView());
            shader.reflection.frameConstantsSize = sizeof(ShadowedFrameConstants);
            shader.reflection.drawConstantsSize = sizeof(GpuSingleDraw::SingleDrawConstants);
            shader.reflection.vertexLocations = {0, 1, 2};
            shader.reflection.textureSlots = 2;
            shader.reflection.textureNames = {"baseColor", "shadowMap"};
            shader.reflection.parameters = {{.name = "tint", .offset = offsetof(GpuSingleDraw::SingleDrawConstants, tint), .components = 4}};
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, BytesOfText(kSingleShadowedLitVertex));
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, BytesOfText(kSingleShadowedLitFragment));
            return shader;
        }

        CompiledShader MakeSingleShadowDepth() {
            CompiledShader shader;
            shader.name = String(GpuSingleDraw::Shaders().shadowDepth.ToStringView());
            shader.reflection.frameConstantsSize = sizeof(ShadowPassConstants);
            shader.reflection.drawConstantsSize = sizeof(GpuSingleDraw::SingleDrawConstants);
            shader.reflection.vertexLocations = {0};
            shader.reflection.fragmentStage = false;
            shader.reflection.parameters = {{.name = "tint", .offset = offsetof(GpuSingleDraw::SingleDrawConstants, tint), .components = 4}};
            shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, BytesOfText(kSingleShadowDepthVertex));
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
        if (name == GpuSingleDraw::Shaders().lit.ToStringView()) {
            return MakeSingleLit();
        }
        if (name == GpuSingleDraw::Shaders().shadowedLit.ToStringView()) {
            return MakeSingleShadowedLit();
        }
        if (name == GpuSingleDraw::Shaders().shadowDepth.ToStringView()) {
            return MakeSingleShadowDepth();
        }
        return {};
    }

}  // namespace BECore::Tests::GpuBackend
