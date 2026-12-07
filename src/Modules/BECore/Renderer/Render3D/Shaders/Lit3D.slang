// The lit pipeline of Renderer3D (the ShaderId "Lit3D"), and with SHADOWED defined the one that reads a shadow map ("Lit3DShadowed"): one
// source for every GPU backend. With INSTANCED ("Lit3DInstanced", "Lit3DShadowedInstanced") what the Draw block holds comes per instance,
// as InstanceData, and there is no Draw block.

#include "ShaderBindings.slangh"

// FrameConstants and DrawConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4x4 viewProjection;
    float4 lightDirection;  // unit, world space, pointing TO the light
    float4 lightColor;      // linear
    float4 ambientColor;    // linear
};

#ifndef INSTANCED
struct DrawConstants {
    float4x4 model;
    float4 tint;  // linear rgb and alpha
};
#endif

// The Frame block: FrameConstants, with SHADOWED the rest of ShadowedFrameConstants behind it
struct FrameBlock {
    FrameConstants lit;
#ifdef SHADOWED
    float4x4 lightViewProjection;
    float4 shadowParams;  // x: one texel of the map in UV, y: the depth bias in map depth units
#endif
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameBlock> frame;
#ifndef INSTANCED
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
#endif
BAGI_TEXTURE(0) Sampler2D baseColor;
#ifdef SHADOWED
BAGI_TEXTURE(1) Sampler2D shadowMap;  // the stored depth in r, unfiltered
#endif

// The locations of Vertex3D (Vertex3D.h), with INSTANCED those of InstanceData (Renderer3DConstants.h) behind them
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
#ifdef INSTANCED
    // The columns of the model matrix: a matrix constructor would take them for rows
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
    [[vk::location(7)]] float4 tint : TEXCOORD5;    // linear rgb and alpha
    [[vk::location(8)]] float4 uvRect : TEXCOORD6;  // xy: where the part of the texture starts, zw: its size
#endif
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 normal : NORMAL;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
#ifdef SHADOWED
    [[vk::location(2)]] float4 lightPosition : TEXCOORD1;  // in the clip space of the light
#endif
#ifdef INSTANCED
    [[vk::location(3)]] nointerpolation float4 tint : TEXCOORD2;
#endif
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
#ifdef INSTANCED
    const float4 world = input.model0 * input.position.x + input.model1 * input.position.y + input.model2 * input.position.z + input.model3;
#else
    const float4 world = mul(draw.model, float4(input.position, 1.0));
#endif
    output.position = mul(frame.lit.viewProjection, world);
#ifdef SHADOWED
    output.lightPosition = mul(frame.lightViewProjection, world);
#endif
    // The model matrix, not its inverse transpose: a non-uniform scale tilts the normal
#ifdef INSTANCED
    output.normal = (input.model0 * input.normal.x + input.model1 * input.normal.y + input.model2 * input.normal.z).xyz;
    output.uv = input.uvRect.xy + input.uv * input.uvRect.zw;
    output.tint = input.tint;
#else
    output.normal = mul(draw.model, float4(input.normal, 0.0)).xyz;
    output.uv = input.uv;
#endif
    return output;
}

#ifdef SHADOWED
static const int kShadowFilterRadius = 1;  // texels to each side of the one the point falls in
static const float kMaxShadowSlope = 4.0;  // the bias grows no further on surfaces the light only grazes
static const float kMinLambert = 0.0001;

// The share of the light that reaches a point: of the texels around it, those that hold nothing nearer to the light than the point
float ShadowShare(float4 lightPosition, float lambert) {
    const float3 ndc = lightPosition.xyz / lightPosition.w;
    // ShadowMapUv() of Renderer3DConstants.h
    const float2 uv = float2(0.5 + ndc.x * 0.5, 0.5 - ndc.y * 0.5);
    if (any(uv < 0.0) || any(uv > 1.0) || ndc.z > 1.0) {
        return 1.0;  // the map says nothing about this point
    }
    // The depth under one texel varies with the tangent of the angle between the surface and the light, so the bias does
    const float tangent = sqrt(max(0.0, 1.0 - lambert * lambert)) / max(lambert, kMinLambert);
    const float reference = ndc.z - frame.shadowParams.y * clamp(tangent, 1.0, kMaxShadowSlope);
    float lit = 0.0;
    for (int y = -kShadowFilterRadius; y <= kShadowFilterRadius; ++y) {
        for (int x = -kShadowFilterRadius; x <= kShadowFilterRadius; ++x) {
            // Level 0 by name: the sample sits behind a branch, where there are no derivatives to rely on
            const float stored = shadowMap.SampleLevel(uv + float2(x, y) * frame.shadowParams.x, 0.0).r;
            lit += reference <= stored ? 1.0 : 0.0;
        }
    }
    const int side = 2 * kShadowFilterRadius + 1;
    return lit / float(side * side);
}
#endif

// The texel is already linear (an sRGB texture) and the target encodes on write, so all of this is linear light
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // LambertTerm() of Renderer3DConstants.h
    const float lambert = max(0.0, dot(normalize(input.normal), frame.lit.lightDirection.xyz));
#ifdef SHADOWED
    const float shadow = ShadowShare(input.lightPosition, lambert);
#else
    const float shadow = 1.0;
#endif
    const float3 light = frame.lit.ambientColor.rgb + frame.lit.lightColor.rgb * lambert * shadow;
    const float4 texel = baseColor.Sample(input.uv);
#ifdef INSTANCED
    const float4 tint = input.tint;
#else
    const float4 tint = draw.tint;
#endif
    return float4(texel.rgb * tint.rgb * light, texel.a * tint.a);
}
