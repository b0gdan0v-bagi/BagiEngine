// The last pass of a scaled 3D picture (the ShaderId "Upscale", UpscalePass): a full-screen triangle that reads the finished picture at
// texture slot 0 and stretches it over the output with the sampler's linear filter. The source is 8-bit sRGB, which the sampler decodes, and
// the output target encodes on write, so the values here are linear. Alpha is 1: the pipeline blends by it, and the picture replaces.

#include "ShaderBindings.slangh"

BAGI_TEXTURE(0) Sampler2D source;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;  // clip space
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position, 0.0, 1.0);
    // Row 0 of a target is the top of the picture, where clip y is +1, on every backend
    output.uv = float2(input.position.x, -input.position.y) * 0.5 + 0.5;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return float4(source.Sample(input.uv).rgb, 1.0);
}
