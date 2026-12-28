#include <Common/Gpu2DMaterialCases.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuMaterialCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The page has no shader tool, so the shaders of the material cases are given to the library as a cook would give them

namespace BECore::Tests::GpuBackend {

    namespace {

        // The Wgsl form of `Gpu2DMaterial::kSource`: `slangc` with BAGI_WGSL, rewritten as a cook does (WgslRewrite.h)
        constexpr StringView kSpriteVertex = R"wgsl(struct _MatrixStorage_float4x4_ColMajorstd140_0
{
    @align(16) data_0 : array<vec4<f32>, i32(4)>,
};
struct FrameConstants_std140_0
{
    @align(16) projection_0 : _MatrixStorage_float4x4_ColMajorstd140_0,
    @align(16) options_0 : vec4<f32>,
};
@binding(0) @group(0) var<uniform> frame_0 : FrameConstants_std140_0;
fn SrgbToLinear_0( value_0 : vec3<f32>) -> vec3<f32>
{
    return select(pow((value_0 + vec3<f32>(0.05499999970197678f)) / vec3<f32>(1.0549999475479126f), vec3<f32>(2.40000009536743164f)), value_0 / vec3<f32>(12.92000007629394531f), value_0 <= vec3<f32>(0.04044999927282333f));
}
struct SpriteVertexOutput_0
{
    @builtin(position) position_0 : vec4<f32>,
    @location(0) color_0 : vec4<f32>,
    @location(3) uv_0 : vec2<f32>,
    @interpolate(flat) @location(1) bounds_0 : vec4<f32>,
    @interpolate(flat) @location(2) values_0 : vec4<f32>,
};
struct vertexInput_0
{
    @location(0) position_1 : vec2<f32>,
    @location(1) color_1 : vec4<f32>,
    @location(2) uv_1 : vec2<f32>,
    @location(3) bounds_1 : vec4<f32>,
    @location(4) values_1 : vec4<f32>,
};
@vertex
fn vsMain( _S1 : vertexInput_0) -> SpriteVertexOutput_0
{
    var output_0 : SpriteVertexOutput_0;
    output_0.position_0 = (((vec4<f32>(_S1.position_1, 0.0f, 1.0f)) * (mat4x4<f32>(frame_0.projection_0.data_0[i32(0)][i32(0)], frame_0.projection_0.data_0[i32(1)][i32(0)], frame_0.projection_0.data_0[i32(2)][i32(0)], frame_0.projection_0.data_0[i32(3)][i32(0)], frame_0.projection_0.data_0[i32(0)][i32(1)], frame_0.projection_0.data_0[i32(1)][i32(1)], frame_0.projection_0.data_0[i32(2)][i32(1)], frame_0.projection_0.data_0[i32(3)][i32(1)], frame_0.projection_0.data_0[i32(0)][i32(2)], frame_0.projection_0.data_0[i32(1)][i32(2)], frame_0.projection_0.data_0[i32(2)][i32(2)], frame_0.projection_0.data_0[i32(3)][i32(2)], frame_0.projection_0.data_0[i32(0)][i32(3)], frame_0.projection_0.data_0[i32(1)][i32(3)], frame_0.projection_0.data_0[i32(2)][i32(3)], frame_0.projection_0.data_0[i32(3)][i32(3)]))));
    var _S2 : vec3<f32>;
    if((frame_0.options_0.x) != 0.0f)
    {
        _S2 = SrgbToLinear_0(_S1.color_1.xyz);
    }
    else
    {
        _S2 = _S1.color_1.xyz;
    }
    output_0.color_0 = vec4<f32>(_S2, _S1.color_1.w);
    output_0.uv_0 = _S1.uv_1;
    output_0.bounds_0 = _S1.bounds_1;
    output_0.values_0 = _S1.values_1;
    return output_0;
}
)wgsl";

        constexpr StringView kSpriteFragment = R"wgsl(@binding(0) @group(1) var sprite_texture_0 : texture_2d<f32>;
@binding(1) @group(1) var sprite_sampler_0 : sampler;
@binding(2) @group(1) var pattern_texture_0 : texture_2d<f32>;
@binding(3) @group(1) var pattern_sampler_0 : sampler;
struct DrawConstants_std140_0
{
    @align(16) color_0 : vec4<f32>,
    @align(16) showPictureUv_0 : f32,
};
@binding(2) @group(0) var<uniform> draw_0 : DrawConstants_std140_0;
struct SpriteVertexOutput_0
{
     position_0 : vec4<f32>,
     color_1 : vec4<f32>,
     uv_0 : vec2<f32>,
    bounds_0 : vec4<f32>,
    values_0 : vec4<f32>,
};
fn SpritePictureUv_0( input_0 : SpriteVertexOutput_0) -> vec2<f32>
{
    var _S1 : vec2<f32> = input_0.bounds_0.xy;
    return (input_0.uv_0 - _S1) / max(input_0.bounds_0.zw - _S1, vec2<f32>(9.99999997475242708e-07f));
}
fn SampleSpriteInside_0( input_1 : SpriteVertexOutput_0,  uv_1 : vec2<f32>) -> vec4<f32>
{
    var width_0 : u32;
    var height_0 : u32;
    {var dim = textureDimensions((sprite_texture_0));((width_0)) = dim.x;((height_0)) = dim.y;};
    var _S2 : vec2<f32> = vec2<f32>(0.5f);
    var _S3 : vec2<f32> = input_1.bounds_0.zw;
    var _S4 : vec2<f32> = input_1.bounds_0.xy;
    var inset_0 : vec2<f32> = min(_S2 / vec2<f32>(f32(width_0), f32(height_0)), (_S3 - _S4) * _S2);
    var _S5 : vec2<f32> = clamp(uv_1, _S4 + inset_0, _S3 - inset_0);
    ;
    var _S6 : vec4<f32> = (textureSample((sprite_texture_0), (sprite_sampler_0), (_S5)));
    var inside_0 : bool;
    if((all((uv_1 >= _S4))))
    {
        inside_0 = (all((uv_1 <= _S3)));
    }
    else
    {
        inside_0 = false;
    }
    var _S7 : vec3<f32> = _S6.xyz;
    var _S8 : f32;
    if(inside_0)
    {
        _S8 = _S6.w;
    }
    else
    {
        _S8 = 0.0f;
    }
    return vec4<f32>(_S7, _S8);
}
struct pixelOutput_0
{
    @location(0) output_0 : vec4<f32>,
};
struct pixelInput_0
{
    @location(0) color_2 : vec4<f32>,
    @location(3) uv_2 : vec2<f32>,
    @interpolate(flat) @location(1) bounds_1 : vec4<f32>,
    @interpolate(flat) @location(2) values_1 : vec4<f32>,
};
@fragment
fn fsMain( _S9 : pixelInput_0, @builtin(position) position_1 : vec4<f32>) -> pixelOutput_0
{
    var _S10 : SpriteVertexOutput_0 = SpriteVertexOutput_0( position_1, _S9.color_2, _S9.uv_2, _S9.bounds_1, _S9.values_1 );
    var place_0 : vec2<f32> = SpritePictureUv_0(_S10);
    var _S11 : vec4<f32> = SampleSpriteInside_0(_S10, _S9.uv_2 + vec2<f32>(_S9.values_1.y, 0.0f)) * _S9.color_2;
    ;
    var plain_0 : vec4<f32> = _S11 * (textureSample((pattern_texture_0), (pattern_sampler_0), (place_0))) * draw_0.color_0;
    var flashed_0 : vec3<f32> = mix(plain_0.xyz, vec3<f32>(1.0f), vec3<f32>(saturate(_S9.values_1.x)));
    var _S12 : vec3<f32>;
    if((draw_0.showPictureUv_0) != 0.0f)
    {
        _S12 = vec3<f32>(place_0, 0.0f);
    }
    else
    {
        _S12 = flashed_0;
    }
    var _S13 : pixelOutput_0 = pixelOutput_0( vec4<f32>(_S12, plain_0.w) );
    return _S13;
}
)wgsl";

        // The Wgsl form of `GpuMaterial::kSource`: `slangc` with BAGI_WGSL, rewritten as a cook does (WgslRewrite.h)
        constexpr StringView kFlatVertex = R"wgsl(struct DrawConstants_std140_0
{
    @align(16) color_0 : vec4<f32>,
    @align(16) size_0 : f32,
};
@binding(2) @group(0) var<uniform> draw_0 : DrawConstants_std140_0;
struct _MatrixStorage_float4x4_ColMajorstd140_0
{
    @align(16) data_0 : array<vec4<f32>, i32(4)>,
};
struct FrameConstants_std140_0
{
    @align(16) viewProjection_0 : _MatrixStorage_float4x4_ColMajorstd140_0,
    @align(16) lightDirection_0 : vec4<f32>,
    @align(16) lightColor_0 : vec4<f32>,
    @align(16) ambientColor_0 : vec4<f32>,
};
@binding(0) @group(0) var<uniform> frame_0 : FrameConstants_std140_0;
struct VertexOutput_0
{
    @builtin(position) position_0 : vec4<f32>,
    @location(0) uv_0 : vec2<f32>,
};
struct vertexInput_0
{
    @location(0) position_1 : vec3<f32>,
    @location(2) uv_1 : vec2<f32>,
    @location(3) model0_0 : vec4<f32>,
    @location(4) model1_0 : vec4<f32>,
    @location(5) model2_0 : vec4<f32>,
    @location(6) model3_0 : vec4<f32>,
};
@vertex
fn vsMain( _S1 : vertexInput_0) -> VertexOutput_0
{
    var position_2 : vec3<f32> = _S1.position_1 * vec3<f32>(draw_0.size_0);
    var output_0 : VertexOutput_0;
    output_0.position_0 = (((_S1.model0_0 * vec4<f32>(position_2.x) + _S1.model1_0 * vec4<f32>(position_2.y) + _S1.model2_0 * vec4<f32>(position_2.z) + _S1.model3_0) * (mat4x4<f32>(frame_0.viewProjection_0.data_0[i32(0)][i32(0)], frame_0.viewProjection_0.data_0[i32(1)][i32(0)], frame_0.viewProjection_0.data_0[i32(2)][i32(0)], frame_0.viewProjection_0.data_0[i32(3)][i32(0)], frame_0.viewProjection_0.data_0[i32(0)][i32(1)], frame_0.viewProjection_0.data_0[i32(1)][i32(1)], frame_0.viewProjection_0.data_0[i32(2)][i32(1)], frame_0.viewProjection_0.data_0[i32(3)][i32(1)], frame_0.viewProjection_0.data_0[i32(0)][i32(2)], frame_0.viewProjection_0.data_0[i32(1)][i32(2)], frame_0.viewProjection_0.data_0[i32(2)][i32(2)], frame_0.viewProjection_0.data_0[i32(3)][i32(2)], frame_0.viewProjection_0.data_0[i32(0)][i32(3)], frame_0.viewProjection_0.data_0[i32(1)][i32(3)], frame_0.viewProjection_0.data_0[i32(2)][i32(3)], frame_0.viewProjection_0.data_0[i32(3)][i32(3)]))));
    output_0.uv_0 = _S1.uv_1;
    return output_0;
}
)wgsl";

        constexpr StringView kFlatFragment = R"wgsl(struct DrawConstants_std140_0
{
    @align(16) color_0 : vec4<f32>,
    @align(16) size_0 : f32,
};
@binding(2) @group(0) var<uniform> draw_0 : DrawConstants_std140_0;
@binding(0) @group(1) var baseColor_texture_0 : texture_2d<f32>;
@binding(1) @group(1) var baseColor_sampler_0 : sampler;
@binding(2) @group(1) var pattern_texture_0 : texture_2d<f32>;
@binding(3) @group(1) var pattern_sampler_0 : sampler;
struct pixelOutput_0
{
    @location(0) output_0 : vec4<f32>,
};
struct pixelInput_0
{
    @location(0) uv_0 : vec2<f32>,
};
@fragment
fn fsMain( _S1 : pixelInput_0, @builtin(position) position_0 : vec4<f32>) -> pixelOutput_0
{
    var _S2 : vec3<f32> = draw_0.color_0.xyz;
    var _S3 : vec3<f32> = _S2 * (textureSample((baseColor_texture_0), (baseColor_sampler_0), (_S1.uv_0))).xyz;
    var _S4 : pixelOutput_0 = pixelOutput_0( vec4<f32>(_S3 * (textureSample((pattern_texture_0), (pattern_sampler_0), (_S1.uv_0))).xyz, draw_0.color_0.w) );
    return _S4;
}
)wgsl";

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
            shader.blobs.Set(ShaderForm::Wgsl, ShaderStage::Vertex, BytesOfText(kSpriteVertex));
            shader.blobs.Set(ShaderForm::Wgsl, ShaderStage::Fragment, BytesOfText(kSpriteFragment));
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
            shader.blobs.Set(ShaderForm::Wgsl, ShaderStage::Vertex, BytesOfText(kFlatVertex));
            shader.blobs.Set(ShaderForm::Wgsl, ShaderStage::Fragment, BytesOfText(kFlatFragment));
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
