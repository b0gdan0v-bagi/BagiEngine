// The reactive share of a picture (the blue of MotionPass's target): how much of a pixel is something whose motion is not written, so that the
// pictures before say little about it. Drawn over the motion with an additive blend, by the coverage: the see-through instances of the lit pass
// (the ShaderId "MotionReactive", with SKINNED "MotionReactiveSkinned") and, with BILLBOARD ("MotionReactiveBillboard"), the billboards. A
// pixel behind what the lit depth holds is left alone. The vertices land where the lit pass put them (Lit3D.slang, Particle3D.slang); a
// vertex stage of a material's own shader is not followed.

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"

// ReactiveMotionConstants of Renderer3DConstants.h
struct FrameConstants {
    float4x4 viewProjection;  // of this picture as the lit pass drew it
    SceneDepthConstants camera;
    float4 cameraRight;
    float4 cameraUp;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
#ifdef SKINNED
#include "Skinning.slangh"
#endif
BAGI_TEXTURE(0) Sampler2D image;
BAGI_TEXTURE(1) Sampler2D sceneDepth;

#ifdef BILLBOARD
// The corner of the quad, then BillboardInstance field by field
struct VertexInput {
    [[vk::location(0)]] float2 corner : POSITION;
    [[vk::location(1)]] float4 placement : TEXCOORD1;
    [[vk::location(2)]] float4 uvRect : TEXCOORD2;
    [[vk::location(3)]] float2 size : TEXCOORD3;
    [[vk::location(4)]] float4 color : COLOR0;  // its alpha alone
};
#else
// Of Vertex3D the position and the UV, then InstanceData: the columns of the model and what says the coverage
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
    [[vk::location(7)]] float4 tint : TEXCOORD5;    // its alpha alone
    [[vk::location(8)]] float4 uvRect : TEXCOORD6;  // xy: where the part of the texture starts, zw: its size
    [[vk::location(9)]] float4 params : TEXCOORD7;  // x: the first joint matrix, z: the alpha cutoff
#ifdef SKINNED
    [[vk::location(10)]] uint4 joints : BLENDINDICES;
    [[vk::location(11)]] float4 weights : BLENDWEIGHT;
#endif
};
#endif

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float viewDepth : TEXCOORD1;                // the w of the clip position
    [[vk::location(2)]] nointerpolation float2 alpha : TEXCOORD2;  // x: the instance's, y: the cutoff
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
#ifdef BILLBOARD
    const float angle = radians(input.placement.w);
    const float2 local = input.corner * input.size;
    const float2 turned = float2(local.x * cos(angle) - local.y * sin(angle), local.x * sin(angle) + local.y * cos(angle));
    const float3 world = input.placement.xyz + frame.cameraRight.xyz * turned.x - frame.cameraUp.xyz * turned.y;
    output.position = mul(frame.viewProjection, float4(world, 1.0));
    output.uv = input.uvRect.xy + (input.corner + 0.5) * input.uvRect.zw;
    output.alpha = float2(input.color.a, 0.0);
#else
    float3 position = input.position;
#ifdef SKINNED
    float4 columns[4];
    BlendJoints(uint(input.params.x), input.joints, input.weights, columns);
    position = (columns[0] * position.x + columns[1] * position.y + columns[2] * position.z + columns[3]).xyz;
#endif
    const float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
    output.position = mul(frame.viewProjection, world);
    output.uv = input.uvRect.xy + input.uv * input.uvRect.zw;
    output.alpha = float2(input.tint.a, input.params.z);
#endif
    output.viewDepth = output.position.w;
    return output;
}

// How far, as a share of its view depth, a surface may be behind what the lit depth says and still count: a see-through mesh wrote that depth
// itself
static const float kDepthTolerance = 0.002;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // Before any discard: a sample needs the derivatives of the neighbours
    float alpha = image.Sample(input.uv).a * input.alpha.x;
    const float stored = StoredDepth(sceneDepth, input.position.xy * frame.camera.texel.xy);
    if (input.alpha.y > 0.0) {
        if (alpha < input.alpha.y) {
            discard;
        }
        alpha = 1.0;
    }
    if (stored < 1.0 && input.viewDepth > LinearViewDepth(stored, frame.camera) * (1.0 + kDepthTolerance)) {
        discard;
    }
    // Added to the blue channel as much as the alpha
    return float4(0.0, 0.0, 1.0, alpha);
}
