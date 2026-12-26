// The views of the depth of the lit pass (the ShaderIds "SceneDepthView" and "SceneNormalView", PostChain): a full-screen triangle that reads
// the depth texture at texture slot 0 and shows the linear depth as a grey from the near plane (black) to the far one, with a white background,
// or the view normal as n * 0.5 + 0.5, with a black background. Both write linear light so that the byte stored in the sRGB output is the
// value times 255.
// With SCENE_VIEW_MOTION ("SceneMotionView") the texture is instead the motion target of MotionPass, shown as 0.5 + motion * frame.view.x in red
// and green and as 0.5 + share / 2 in blue, the share being the reactive one, cut to 1.

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"
#include "Srgb.slangh"

struct FrameConstants {
#ifdef SCENE_VIEW_MOTION
    float4 view;  // MotionViewConstants: x, the scale
#else
    SceneDepthConstants camera;
#endif
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
#ifdef SCENE_VIEW_MOTION
BAGI_TEXTURE(0) Sampler2D sceneMotion;
#else
BAGI_TEXTURE(0) Sampler2D sceneDepth;
#endif

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;  // clip space
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position, 0.0, 1.0);
    // Row 0 of a target is the top of the picture, where clip y is +1, on every backend
    output.uv = float2(input.position.x, -input.position.y) * 0.5 + 0.5;
    return output;
}

// One return, no early one (Fxaa.slang says why)
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
#ifndef SCENE_VIEW_MOTION
    const float depth = StoredDepth(sceneDepth, input.uv);
#endif
#if defined(SCENE_VIEW_MOTION)
    const float3 motion = sceneMotion.SampleLevel(input.uv, 0.0).rgb;
    const float3 value = saturate(float3(0.5 + motion.xy * frame.view.x, 0.5 + 0.5 * motion.z));
#elif defined(SCENE_VIEW_DEPTH)
    float3 value = float3(1.0, 1.0, 1.0);
    if (depth < 1.0) {
        const float nearPlane = frame.camera.projection.x;
        const float farPlane = frame.camera.projection.y;
        const float grey = (LinearViewDepth(depth, frame.camera) - nearPlane) / (farPlane - nearPlane);
        value = float3(grey, grey, grey);
    }
#elif defined(SCENE_VIEW_NORMALS)
    float3 value = float3(0.0, 0.0, 0.0);
    if (depth < 1.0) {
        value = ViewNormal(sceneDepth, input.uv, depth, frame.camera) * 0.5 + 0.5;
    }
#else
#error "SceneDepthView.slang needs SCENE_VIEW_DEPTH, SCENE_VIEW_NORMALS or SCENE_VIEW_MOTION"
#endif
    return float4(SrgbToLinear(value), 1.0);
}
