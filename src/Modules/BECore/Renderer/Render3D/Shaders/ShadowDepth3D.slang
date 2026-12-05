// The depth-only pipeline of a shadow map (the ShaderId "ShadowDepth3D"): the vertex stage alone, the rasterizer writes the depth

#include "ShaderBindings.slangh"

// ShadowPassConstants and DrawConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct ShadowPassConstants {
    float4x4 lightViewProjection;
};

struct DrawConstants {
    float4x4 model;
    float4 tint;  // not read here: the block is the one of the lit pipeline
};

BAGI_FRAME_BLOCK ConstantBuffer<ShadowPassConstants> frame;
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

// Of Vertex3D (Vertex3D.h) the position only
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
};

[shader("vertex")]
float4 vsMain(VertexInput input) : SV_Position {
    return mul(frame.lightViewProjection, mul(draw.model, float4(input.position, 1.0)));
}
