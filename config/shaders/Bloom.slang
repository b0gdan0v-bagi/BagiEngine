// The bloom passes of the post chain (the ShaderIds "BloomThreshold", "BloomDownsample" and "BloomUpsample", BloomChain): a full-screen
// triangle that reads one HDR texture at slot 0 with the linear sampler. Every stage writes alpha 1.
//
// The dual filter is Marius Bjorge's "Bandwidth-efficient rendering" (SIGGRAPH 2015): the downsample takes its four corners and its centre
// from the larger level, the upsample a tent from the smaller one, and the bilinear sampler does half of the averaging. The soft knee of
// the threshold is the quadratic that Keijiro Takahashi's KinoBloom uses (it joins the hard cut at threshold + knee).

#include "ShaderBindings.slangh"
#include "Finite.slangh"

// BloomThresholdConstants and BloomSampleConstants of Renderer3DConstants.h: the bytes arrive as they are
struct FrameConstants {
    // x, y: the size of one texel of the sampled texture in UV
#if defined(BLOOM_THRESHOLD)
    // z: the threshold in linear light, w: the knee in linear light
#else
    // z: the factor of the result (the upsample reads it; the downsample leaves it alone)
#endif
    float4 params;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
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

float3 SampleHeld(float2 uv) {
    return HoldHdr(source.Sample(uv).rgb);
}

#if defined(BLOOM_THRESHOLD)

// What of one tap is above the threshold: brightness is the largest channel, and below threshold + knee the cut is a quadratic that
// starts at 0 at threshold - knee, so the edge of the halo does not flicker as a pixel crosses the threshold
float3 BrightPart(float2 uv) {
    const float3 color = SampleHeld(uv);
    const float threshold = frame.params.z;
    const float knee = frame.params.w;
    const float brightness = max(color.r, max(color.g, color.b));
    float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 1e-5);
    const float contribution = max(soft, brightness - threshold) / max(brightness, 1e-5);
    return color * contribution;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // The first half-size level: the threshold on every tap, then the weights of the downsample below
    const float2 texel = frame.params.xy;
    float3 sum = BrightPart(input.uv) * 4.0;
    sum += BrightPart(input.uv + float2(-texel.x, -texel.y));
    sum += BrightPart(input.uv + float2(texel.x, -texel.y));
    sum += BrightPart(input.uv + float2(-texel.x, texel.y));
    sum += BrightPart(input.uv + float2(texel.x, texel.y));
    return float4(sum / 8.0, 1.0);
}

#elif defined(BLOOM_DOWNSAMPLE)

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // The texel is the larger source's: the taps lie on its corners, where the sampler averages four texels each
    const float2 texel = frame.params.xy;
    float3 sum = SampleHeld(input.uv) * 4.0;
    sum += SampleHeld(input.uv + float2(-texel.x, -texel.y));
    sum += SampleHeld(input.uv + float2(texel.x, -texel.y));
    sum += SampleHeld(input.uv + float2(-texel.x, texel.y));
    sum += SampleHeld(input.uv + float2(texel.x, texel.y));
    return float4(sum / 8.0, 1.0);
}

#elif defined(BLOOM_UPSAMPLE)

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // The texel is the smaller source's: the axes are a whole texel away, the diagonals half a texel with twice the weight. The pipeline
    // blends this into the larger level (add), so what the level held stays
    const float2 texel = frame.params.xy;
    const float2 diagonal = texel * 0.5;
    float3 sum = SampleHeld(input.uv + float2(-texel.x, 0.0));
    sum += SampleHeld(input.uv + float2(texel.x, 0.0));
    sum += SampleHeld(input.uv + float2(0.0, -texel.y));
    sum += SampleHeld(input.uv + float2(0.0, texel.y));
    sum += SampleHeld(input.uv + float2(-diagonal.x, -diagonal.y)) * 2.0;
    sum += SampleHeld(input.uv + float2(diagonal.x, -diagonal.y)) * 2.0;
    sum += SampleHeld(input.uv + float2(-diagonal.x, diagonal.y)) * 2.0;
    sum += SampleHeld(input.uv + float2(diagonal.x, diagonal.y)) * 2.0;
    return float4(sum / 12.0 * frame.params.z, 1.0);
}

#else
#error "Bloom.slang needs BLOOM_THRESHOLD, BLOOM_DOWNSAMPLE or BLOOM_UPSAMPLE"
#endif
