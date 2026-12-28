// The source of the screen-space reflections (the ShaderIds "ScreenReflectionCopy" and "ScreenReflectionDownsample",
// ScreenReflectionSource): a full-screen triangle that reads one HDR texture at slot 0 with the linear sampler. The copy writes a level
// into its tile of the atlas, the viewport, texel for texel; the downsample halves a level. Both write alpha 1.
//
// The downsample is that of Bjorge's dual filter (DualFilter.slangh), the taps read as they are.

#include "ShaderBindings.slangh"
#include "Finite.slangh"
#include "FullScreen.slangh"
#include "DualFilter.slangh"

#if defined(SCREEN_REFLECTION_DOWNSAMPLE)
// ScreenReflectionSourceConstants of Renderer3DConstants.h: the bytes arrive as they are
struct FrameConstants {
    // x, y: the size of one texel of the sampled texture in UV
    float4 params;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
#endif

BAGI_TEXTURE(0) Sampler2D source;

#if defined(SCREEN_REFLECTION_COPY)

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return float4(HoldHdr(source.Sample(input.uv).rgb), 1.0);
}

#elif defined(SCREEN_REFLECTION_DOWNSAMPLE)

float3 SampleSource(float2 uv) {
    return source.Sample(uv).rgb;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.params.xy;
    return float4(BAGI_DUAL_FILTER_DOWNSAMPLE(SampleSource, input.uv, texel), 1.0);
}

#else
#error "ScreenReflectionSource.slang needs SCREEN_REFLECTION_COPY or SCREEN_REFLECTION_DOWNSAMPLE"
#endif
