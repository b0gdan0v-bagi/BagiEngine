// The depth-only pipeline of a shadow map (the ShaderId "ShadowDepth3D"): the vertex stage alone, the rasterizer writes the depth. With
// INSTANCED ("ShadowDepth3DInstanced") the model comes per instance, from InstanceData, and there is no Draw block. With SKINNED besides
// ("ShadowDepth3DSkinned") the vertices are SkinnedVertex3D and follow the joint matrices of a storage buffer, so a pose casts its own shadow.

#include "ShaderBindings.slangh"

// ShadowPassConstants and DrawConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct ShadowPassConstants {
    float4x4 lightViewProjection;
};

#ifndef INSTANCED
struct DrawConstants {
    float4x4 model;
    float4 tint;  // not read here: the block is the one of the lit pipeline
};
#endif

BAGI_FRAME_BLOCK ConstantBuffer<ShadowPassConstants> frame;
#ifndef INSTANCED
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
#endif
#ifdef SKINNED
#include "Skinning.slangh"
#endif

// Of Vertex3D (Vertex3D.h) the position only, with INSTANCED of InstanceData (Renderer3DConstants.h) the columns of the model
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
#ifdef INSTANCED
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
#endif
#ifdef SKINNED
    [[vk::location(9)]] float4 params : TEXCOORD7;  // x: the first joint matrix
    [[vk::location(10)]] uint4 joints : BLENDINDICES;
    [[vk::location(11)]] float4 weights : BLENDWEIGHT;
#endif
};

[shader("vertex")]
float4 vsMain(VertexInput input) : SV_Position {
    float3 position = input.position;
#ifdef SKINNED
    float4 columns[4];
    BlendJoints(uint(input.params.x), input.joints, input.weights, columns);
    position = (columns[0] * position.x + columns[1] * position.y + columns[2] * position.z + columns[3]).xyz;
#endif
#ifdef INSTANCED
    const float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
#else
    const float4 world = mul(draw.model, float4(position, 1.0));
#endif
    return mul(frame.lightViewProjection, world);
}
