// The pipelines of the 2D path (the ShaderId "Draw2D", GpuPainter2D): triangles that arrive in output pixels, a texel times the vertex
// colour.

#include "ShaderBindings.slangh"

// Draw2DConstants of GpuPainter2D.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4x4 projection;  // output pixels, Y down, to clip space
    float4 options;       // x: not 0 for an sRGB target
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D image;

// GeometryVertex as it is
struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
    [[vk::location(1)]] float4 color : COLOR0;  // an sRGB value, straight alpha
    [[vk::location(2)]] float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
};

// The exact sRGB transfer function
float3 SrgbToLinear(float3 value) {
    const float3 low = value / 12.92;
    const float3 high = pow((value + 0.055) / 1.055, float3(2.4));
    return select(value <= float3(0.04045), low, high);
}

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    output.position = mul(frame.projection, float4(input.position, 0.0, 1.0));
    // An sRGB target encodes on write, so its colour is made linear here; alpha is coverage and stays
    output.color = float4(frame.options.x != 0.0 ? SrgbToLinear(input.color.rgb) : input.color.rgb, input.color.a);
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // The sampler of an sRGB texture decodes the texel
    return image.Sample(input.uv) * input.color;
}
