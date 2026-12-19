// The billboards of the lit pass (the ShaderId "Particle3D", Renderer3D): a unit quad per instance, laid out along the camera's right and up so
// that it faces the camera, a texel times the instance's colour.

#include "ShaderBindings.slangh"
#include "Srgb.slangh"

// The front of LitFrameConstants of Renderer3DConstants.h
struct FrameConstants {
    float4x4 viewProjection;
};

// BillboardDrawConstants of Renderer3DConstants.h
struct DrawConstants {
    float4 cameraRight;
    float4 cameraUp;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D image;

// The corner of the quad, then BillboardInstance field by field
struct VertexInput {
    [[vk::location(0)]] float2 corner : POSITION;     // -0.5 to 0.5, x to the right, y down the screen
    [[vk::location(1)]] float4 placement : TEXCOORD1;  // the centre, and the rotation in degrees, clockwise on the screen
    [[vk::location(2)]] float4 uvRect : TEXCOORD2;
    [[vk::location(3)]] float2 size : TEXCOORD3;
    [[vk::location(4)]] float4 color : COLOR0;  // an sRGB value, straight alpha
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    const float angle = radians(input.placement.w);
    const float2 local = input.corner * input.size;
    const float2 turned = float2(local.x * cos(angle) - local.y * sin(angle), local.x * sin(angle) + local.y * cos(angle));
    const float3 world = input.placement.xyz + draw.cameraRight.xyz * turned.x - draw.cameraUp.xyz * turned.y;
    VertexOutput output;
    output.position = mul(frame.viewProjection, float4(world, 1.0));
    // The target encodes on write, so the colour is made linear here; alpha is coverage and stays
    output.color = float4(SrgbToLinear(input.color.rgb), input.color.a);
    output.uv = input.uvRect.xy + (input.corner + 0.5) * input.uvRect.zw;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // The sampler of an sRGB texture decodes the texel
    return image.Sample(input.uv) * input.color;
}
