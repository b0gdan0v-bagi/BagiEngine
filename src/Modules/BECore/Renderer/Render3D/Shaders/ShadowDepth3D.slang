// The depth-only pipeline of a shadow map (the ShaderId "ShadowDepth3D"): the vertex stage alone, the rasterizer writes the depth. With
// INSTANCED ("ShadowDepth3DInstanced") the model comes per instance, from InstanceData, and there is no Draw block.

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

// Of Vertex3D (Vertex3D.h) the position only, with INSTANCED of InstanceData (Renderer3DConstants.h) the columns of the model
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
#ifdef INSTANCED
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
#endif
};

[shader("vertex")]
float4 vsMain(VertexInput input) : SV_Position {
#ifdef INSTANCED
    const float4 world = input.model0 * input.position.x + input.model1 * input.position.y + input.model2 * input.position.z + input.model3;
#else
    const float4 world = mul(draw.model, float4(input.position, 1.0));
#endif
    return mul(frame.lightViewProjection, world);
}
