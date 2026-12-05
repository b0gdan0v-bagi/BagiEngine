// The lit pipeline of Renderer3D (the ShaderId "Lit3D"), and with SHADOWED defined the one that reads a shadow map ("Lit3DShadowed"): one
// source for every GPU backend.

// FrameConstants and DrawConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4x4 viewProjection;
    float4 lightDirection;  // unit, world space, pointing TO the light
    float4 lightColor;      // linear
    float4 ambientColor;    // linear
};

struct DrawConstants {
    float4x4 model;
    float4 tint;  // linear rgb and alpha
};

// The Frame block: FrameConstants, with SHADOWED the rest of ShadowedFrameConstants behind it
struct FrameBlock {
    FrameConstants lit;
#ifdef SHADOWED
    float4x4 lightViewProjection;
    float4 shadowParams;  // x: one texel of the map in UV, y: the depth bias in map depth units
#endif
};

[[vk::binding(0, 0)]] ConstantBuffer<FrameBlock> frame;
[[vk::push_constant]] ConstantBuffer<DrawConstants> draw;
// Texture slot n is set 1 + n
[[vk::binding(0, 1)]] Sampler2D baseColor;
#ifdef SHADOWED
[[vk::binding(0, 2)]] Sampler2D shadowMap;  // the stored depth in r, unfiltered
#endif

// The locations of Vertex3D (Vertex3D.h)
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 normal : NORMAL;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
#ifdef SHADOWED
    [[vk::location(2)]] float4 lightPosition : TEXCOORD1;  // in the clip space of the light
#endif
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    const float4 world = mul(draw.model, float4(input.position, 1.0));
    output.position = mul(frame.lit.viewProjection, world);
#ifdef SHADOWED
    output.lightPosition = mul(frame.lightViewProjection, world);
#endif
    // The model matrix, not its inverse transpose: a non-uniform scale tilts the normal
    output.normal = mul(draw.model, float4(input.normal, 0.0)).xyz;
    output.uv = input.uv;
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
    return float4(texel.rgb * draw.tint.rgb * light, texel.a * draw.tint.a);
}
