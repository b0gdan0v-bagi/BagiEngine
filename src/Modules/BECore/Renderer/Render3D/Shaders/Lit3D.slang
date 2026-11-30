// The lit pipeline of Renderer3D (the ShaderId "Lit3D"): one source for every GPU backend.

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

[[vk::binding(0, 0)]] ConstantBuffer<FrameConstants> frame;
[[vk::push_constant]] ConstantBuffer<DrawConstants> draw;
// Texture slot n is set 1 + n
[[vk::binding(0, 1)]] Sampler2D baseColor;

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
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    output.position = mul(frame.viewProjection, mul(draw.model, float4(input.position, 1.0)));
    // The model matrix, not its inverse transpose: a non-uniform scale tilts the normal
    output.normal = mul(draw.model, float4(input.normal, 0.0)).xyz;
    output.uv = input.uv;
    return output;
}

// The texel is already linear (an sRGB texture) and the target encodes on write, so all of this is linear light
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // LambertTerm() of Renderer3DConstants.h
    const float lambert = max(0.0, dot(normalize(input.normal), frame.lightDirection.xyz));
    const float3 light = frame.ambientColor.rgb + frame.lightColor.rgb * lambert;
    const float4 texel = baseColor.Sample(input.uv);
    return float4(texel.rgb * draw.tint.rgb * light, texel.a * draw.tint.a);
}
