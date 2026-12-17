// The FXAA pass of the LDR chain (the ShaderId "Fxaa", LdrChain): a full-screen triangle that reads the display picture at texture slot 0
// (what the tonemap or the grade wrote: linear light, the sampler decoded the 8-bit sRGB), smooths the edges the luma shows and writes
// linear light with alpha 1 (the target encodes sRGB).
//
// FXAA is Timothy Lottes' (NVIDIA, "FXAA"); this is its compact form as Matt DesLauriers' `glsl-fxaa` has it: five taps (the centre and the
// four diagonal neighbours), a blur direction from the luma differences across the diagonals, two blends along it, and the choice between
// the narrow and the wide one by whether the wide one leaves the luma range of the taps. Added to it: a contrast early-out, so that a flat
// pixel is returned as it is read, and the taps are on the perceptual (sRGB) scale, where the edges the eye sees have their contrast.

#include "ShaderBindings.slangh"
#include "Srgb.slangh"

// FxaaConstants of Renderer3DConstants.h: the bytes arrive as they are
struct FrameConstants {
    float4 params;  // xy: the size of one texel in UV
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

static const float3 kLuma = float3(0.299, 0.587, 0.114);
static const float kContrastFloor = 1.0 / 24.0;     // a luma range below this is no edge
static const float kContrastRelative = 1.0 / 8.0;   // nor is one below this share of the brightest tap
static const float kReduceMin = 1.0 / 128.0;        // keeps the direction's scale finite on a diagonal edge of a flat area
static const float kReduceMul = 1.0 / 8.0;
static const float kSpanMax = 8.0;                  // the longest blur, in texels

// A tap on the perceptual scale; level 0 by name, as the texture has no mips and the early-out below is a branch
float3 Tap(float2 uv) {
    return LinearToSrgb(source.SampleLevel(uv, 0.0).rgb);
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.params.xy;
    const float3 rgbM = Tap(input.uv);
    const float3 rgbNW = Tap(input.uv + float2(-texel.x, -texel.y));
    const float3 rgbNE = Tap(input.uv + float2(texel.x, -texel.y));
    const float3 rgbSW = Tap(input.uv + float2(-texel.x, texel.y));
    const float3 rgbSE = Tap(input.uv + float2(texel.x, texel.y));

    const float lumaM = dot(rgbM, kLuma);
    const float lumaNW = dot(rgbNW, kLuma);
    const float lumaNE = dot(rgbNE, kLuma);
    const float lumaSW = dot(rgbSW, kLuma);
    const float lumaSE = dot(rgbSE, kLuma);
    const float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    const float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    // One return, no early one: SPIR-V Cross wraps a function that returns early in do { ... } while (false), and SwiftShader (the WebGL of
    // a machine without a GPU, and of the browser smoke) hangs the page on that loop around this many branches
    float3 color;
    if (lumaMax - lumaMin < max(kContrastFloor, lumaMax * kContrastRelative)) {
        // No edge: the centre texel as it was read, with no conversion either way
        color = source.SampleLevel(input.uv, 0.0).rgb;
    } else {
        float2 dir = float2(-((lumaNW + lumaNE) - (lumaSW + lumaSE)), (lumaNW + lumaSW) - (lumaNE + lumaSE));
        const float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * kReduceMul), kReduceMin);
        const float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
        dir = clamp(dir * rcpDirMin, float2(-kSpanMax), float2(kSpanMax)) * texel;

        const float3 rgbA = 0.5 * (Tap(input.uv + dir * (1.0 / 3.0 - 0.5)) + Tap(input.uv + dir * (2.0 / 3.0 - 0.5)));
        const float3 rgbB = rgbA * 0.5 + 0.25 * (Tap(input.uv + dir * -0.5) + Tap(input.uv + dir * 0.5));
        const float lumaB = dot(rgbB, kLuma);
        color = SrgbToLinear((lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB);
    }
    return float4(color, 1.0);
}
