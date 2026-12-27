// The source of the screen-space reflections (the ShaderIds "ScreenReflectionCopy" and "ScreenReflectionDownsample",
// ScreenReflectionSource): a full-screen triangle that reads one HDR texture at slot 0 with the linear sampler. The copy writes a level
// into its tile of the atlas, the viewport, texel for texel; the downsample halves a level. Both write alpha 1.
//
// The downsample is that of Bjorge's dual filter (Bloom.slang): the centre and the four diagonals a texel of the source away.

#include "ShaderBindings.slangh"
#include "Finite.slangh"

#if defined(SCREEN_REFLECTION_DOWNSAMPLE)
// ScreenReflectionSourceConstants of Renderer3DConstants.h: the bytes arrive as they are
struct FrameConstants {
    // x, y: the size of one texel of the sampled texture in UV
    float4 params;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
#endif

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

#if defined(SCREEN_REFLECTION_COPY)

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return float4(HoldHdr(source.Sample(input.uv).rgb), 1.0);
}

#elif defined(SCREEN_REFLECTION_DOWNSAMPLE)

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.params.xy;
    float3 sum = source.Sample(input.uv).rgb * 4.0;
    sum += source.Sample(input.uv + float2(-texel.x, -texel.y)).rgb;
    sum += source.Sample(input.uv + float2(texel.x, -texel.y)).rgb;
    sum += source.Sample(input.uv + float2(-texel.x, texel.y)).rgb;
    sum += source.Sample(input.uv + float2(texel.x, texel.y)).rgb;
    return float4(sum / 8.0, 1.0);
}

#else
#error "ScreenReflectionSource.slang needs SCREEN_REFLECTION_COPY or SCREEN_REFLECTION_DOWNSAMPLE"
#endif
