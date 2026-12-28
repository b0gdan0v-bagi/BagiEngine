// The sky of the lit pass (the ShaderId "Sky", Renderer3D): a full-screen triangle drawn before every instance, that looks up the environment
// texture (level 0, the sky itself) along the direction of each pixel and writes it in linear light with alpha 1. The instances then cover
// it or blend over it; it is never fogged.

#include "ShaderBindings.slangh"
#include "Environment.slangh"
#include "Finite.slangh"

// SkyConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4 right;    // xyz: the camera's right times tan(fovY / 2) * aspect; w: the height of one sky of a pair, 0 for a single sky
    float4 up;       // xyz: the camera's up times tan(fovY / 2); w: the pair's weight
    float4 forward;  // xyz: the way the camera looks
    float4 sky;      // x: the intensity; y, z: cosine and sine of the environment's yaw
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D environmentMap;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;  // clip space
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 clip : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    // Depth 1 at w 1 is inside the clip volume of every backend, and the pass neither tests nor writes depth
    output.position = float4(input.position, 1.0, 1.0);
    output.clip = input.position;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // SkyDirection of EnvironmentShading.h
    const float3 direction = normalize(frame.forward.xyz + frame.right.xyz * input.clip.x + frame.up.xyz * input.clip.y);
    // The sky turns by the yaw, so the direction it is asked for turns the other way, as the lit shaders do
    const float3 turned = RotateAboutY(direction, frame.sky.y, -frame.sky.z);
    // By level 0 and never an automatic one: the derivative jumps where atan2 wraps, and the image has levels
    const float3 radiance = SampleEnvironment(environmentMap, turned, 0.0, frame.right.w, frame.up.w);
    return float4(HoldHdr(radiance * frame.sky.x), 1.0);
}
