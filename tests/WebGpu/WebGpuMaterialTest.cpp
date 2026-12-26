#include <Common/GpuMaterialCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The page has no shader tool, so the shader of the case is given to the library as a cook would give it

namespace BECore::Tests {

    namespace {

        // The Wgsl form of `GpuMaterial::kSource`: `slangc` with BAGI_WGSL, rewritten as a cook does (WgslRewrite.h)
        constexpr StringView kVertex = R"wgsl(struct DrawConstants_std140_0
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

        constexpr StringView kFragment = R"wgsl(struct DrawConstants_std140_0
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
            shader.blobs.Set(ShaderForm::Wgsl, ShaderStage::Vertex, BytesOfText(kVertex));
            shader.blobs.Set(ShaderForm::Wgsl, ShaderStage::Fragment, BytesOfText(kFragment));
            return shader;
        }

    }  // namespace

    TEST(WebGpuMaterialTest, AGameMaterialDrawsWithItsShaderAndValues) {
        WithWebGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGpuRendererBackend& backend) {
            CoreManager::GetShaderLibrary().Add(MakeGameFlat());
            GpuMaterial::ExpectAMaterialOfGameFlatToDraw(backend);
        });
    }

}  // namespace BECore::Tests
