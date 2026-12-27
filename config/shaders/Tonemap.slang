// The tonemap pass of the post chain (the ShaderIds "TonemapAces" and "TonemapAgx", PostChain): a full-screen triangle that reads the HDR
// target at texture slot 0, scales it by the exposure and writes the display colour. The output is linear: the output target encodes sRGB
// on write, as for every other shader.

#include "ShaderBindings.slangh"
#include "Finite.slangh"

// TonemapConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4 params;  // x: the exposure, a factor of the linear colour
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D hdr;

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

#if defined(TONEMAP_AGX)

// AgX in the polynomial fit that Benjamin Wrensch published for Troy Sobotka's AgX (the "default contrast" look); the matrices are the
// inset and its inverse of that fit. The log2 range is the 16.5 stops AgX covers, around middle gray.
float3 AgxContrast(float3 x) {
    const float3 x2 = x * x;
    const float3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

float3 Tonemap(float3 color) {
    const float3x3 inset = float3x3(0.842479062253094, 0.0784335999999992, 0.0792237451477643,
                                    0.0423282422610123, 0.878468636469772, 0.0791661274605434,
                                    0.0423756549057051, 0.0784336, 0.879142973793104);
    const float3x3 outset = float3x3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                                     -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                                     -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393;
    const float maxEv = 4.026069;
    float3 value = mul(inset, max(color, float3(1e-10)));
    value = clamp(log2(value), float3(minEv), float3(maxEv));
    value = (value - minEv) / (maxEv - minEv);
    value = AgxContrast(value);
    value = mul(outset, value);
    // The fit ends in the display's 2.2 power curve; the target encodes sRGB itself, so the value is made linear here
    return saturate(pow(max(value, float3(0.0)), float3(2.2)));
}

#elif defined(TONEMAP_ACES)

// ACES in the fit of Stephen Hill (the BakingLab "ACESFitted"): the sRGB to AP1 matrix, the RRT and ODT as a rational curve, the matrix
// back to sRGB. Without BakingLab's pre-exposure of 1 / 0.6: the exposure is the camera's.
float3 RrtAndOdtFit(float3 v) {
    const float3 a = v * (v + 0.0245786) - 0.000090537;
    const float3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}

float3 Tonemap(float3 color) {
    const float3x3 toAp1 = float3x3(0.59719, 0.35458, 0.04823,
                                    0.07600, 0.90834, 0.01566,
                                    0.02840, 0.13383, 0.83777);
    const float3x3 toSrgb = float3x3(1.60475, -0.53108, -0.07367,
                                     -0.10208, 1.10813, -0.00605,
                                     -0.00327, -0.07276, 1.07602);
    return saturate(mul(toSrgb, RrtAndOdtFit(mul(toAp1, color))));
}

#else
#error "Tonemap.slang needs TONEMAP_ACES or TONEMAP_AGX"
#endif

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float3 color = HoldHdr(hdr.Sample(input.uv).rgb) * frame.params.x;
    return float4(Tonemap(color), 1.0);
}
