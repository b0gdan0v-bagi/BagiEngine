// The motion of what moved by itself (the ShaderId "ObjectMotion", with SKINNED "ObjectMotionSkinned"; MotionPass): drawn over the camera's
// motion with the place of now and of the previous moment per instance. With WIND ("ObjectMotionWind") the instances are those of an instance
// set, drawn from its own buffer of InstanceData, and what moves them is the wind, bent as Lit3D.slang bends them, then and now. The pass has no
// depth attachment: a pixel is kept only where the lit pass's depth says this very surface is seen, so what is hidden, cut out or faded needs no
// logic of its own.

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"
#include "Motion.slangh"
#ifdef WIND
#include "Wind.slangh"
#endif

// ObjectMotionConstants of Renderer3DConstants.h, with WIND WindMotionConstants
struct FrameConstants {
    float4x4 viewProjection;          // of this picture as the lit pass drew it
    float4x4 currentViewProjection;   // the same without jitter
    float4x4 previousViewProjection;  // of the previous moment, without jitter
    SceneDepthConstants camera;       // of the depth the lit pass wrote
#ifdef WIND
    float4 wind;                      // as LitFrameConstants has it, of this picture
    float4 windPhase;
    float4 previousWind;              // of the previous moment
    float4 previousWindPhase;
#endif
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
#ifdef SKINNED
#include "Skinning.slangh"
#endif
BAGI_TEXTURE(0) Sampler2D sceneDepth;

// Of Vertex3D the position, then MotionInstanceData: the columns of both model matrices and, for a skinned mesh, where both poses begin.
// With WIND of InstanceData the columns of the model, the root and the bend
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
#ifdef WIND
    [[vk::location(12)]] float4 lights : TEXCOORD5;  // xyz: the root, w: its turn of the sway
    [[vk::location(13)]] float4 pbr : TEXCOORD6;     // w: the bend, 0 for a rigid one
#else
    [[vk::location(7)]] float4 previous0 : TEXCOORD5;
    [[vk::location(8)]] float4 previous1 : TEXCOORD6;
    [[vk::location(9)]] float4 previous2 : TEXCOORD7;
#ifdef SKINNED
    [[vk::location(10)]] uint4 joints : BLENDINDICES;
    [[vk::location(11)]] float4 weights : BLENDWEIGHT;
#endif
    [[vk::location(12)]] float4 previous3 : TEXCOORD8;
#ifdef SKINNED
    [[vk::location(13)]] float4 poses : TEXCOORD9;  // x: the first joint matrix now, y: that of before
#endif
#endif
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 current : TEXCOORD0;   // in clip space, without jitter
    [[vk::location(1)]] float4 previous : TEXCOORD1;  // the same at the previous moment
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
#ifdef WIND
    float4 world = input.model0 * input.position.x + input.model1 * input.position.y + input.model2 * input.position.z + input.model3;
    float4 previousWorld = world;
    if (input.pbr.w > 0.0) {
        world.xz += WindOffset(frame.wind, frame.windPhase, input.lights, input.pbr.w, world.y);
        previousWorld.xz += WindOffset(frame.previousWind, frame.previousWindPhase, input.lights, input.pbr.w, previousWorld.y);
    }
#else
    float3 position = input.position;
    float3 before = input.position;
#ifdef SKINNED
    // As the lit pass skins, so that the depths agree
    float4 columns[4];
    BlendJoints(uint(input.poses.x), input.joints, input.weights, columns);
    position = (columns[0] * input.position.x + columns[1] * input.position.y + columns[2] * input.position.z + columns[3]).xyz;
    BlendJoints(uint(input.poses.y), input.joints, input.weights, columns);
    before = (columns[0] * input.position.x + columns[1] * input.position.y + columns[2] * input.position.z + columns[3]).xyz;
#endif
    const float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
    const float4 previousWorld = input.previous0 * before.x + input.previous1 * before.y + input.previous2 * before.z + input.previous3;
#endif
    VertexOutput output;
    output.position = mul(frame.viewProjection, world);
    output.current = mul(frame.currentViewProjection, world);
    output.previous = mul(frame.previousViewProjection, previousWorld);
    return output;
}

// How far, as a share of its view depth, a surface may be from what the lit depth says and still be the one that is seen
static const float kDepthTolerance = 0.002;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float stored = StoredDepth(sceneDepth, input.position.xy * frame.camera.texel.xy);
    // The w of a clip position of a perspective camera is the view depth
    if (!(stored < 1.0) || abs(input.current.w - LinearViewDepth(stored, frame.camera)) > input.current.w * kDepthTolerance) {
        discard;
    }
    return float4(MotionFrom(UvOfClip(input.current), input.previous), 0.0, 1.0);
}
