// The sharpening of the temporal anti-aliasing (the ShaderId "TemporalSharpen", TemporalChain): writes the history of this picture into the HDR
// target, each pixel pushed away from the mean of the four beside it, but never past the darkest or the brightest of the five, so no edge rings.
// The history itself is not sharpened: it would be again at every moment. Alpha 1, so the blend replaces.

#include "ShaderBindings.slangh"
#include "Temporal.slangh"

// TemporalSharpenConstants of Renderer3DConstants.h
struct FrameConstants {
    float4 params;  // x: the sharpness, 0 to 1, zw: one texel of the history in UV
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D history;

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

// One return, no early one (Fxaa.slang says why)
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.params.zw;
    const float2 uv = (floor(input.uv / texel) + 0.5) * texel;
    float3 result = history.SampleLevel(uv, 0.0).rgb;
    if (frame.params.x > 0.0) {
        const float3 own = Compress(result);
        const float2 sides[4] = {float2(-texel.x, 0.0), float2(texel.x, 0.0), float2(0.0, -texel.y), float2(0.0, texel.y)};
        float3 lowest = own;
        float3 highest = own;
        float3 sum = float3(0.0, 0.0, 0.0);
        for (int i = 0; i < 4; ++i) {
            const float3 side = Compress(history.SampleLevel(uv + sides[i], 0.0).rgb);
            lowest = min(lowest, side);
            highest = max(highest, side);
            sum += side;
        }
        result = Expand(clamp(own + (own - sum * 0.25) * frame.params.x, lowest, highest));
    }
    return float4(result, 1.0);
}
