// The motion of each pixel of the lit pass's picture as the camera alone moved it (the ShaderId "CameraMotion", MotionPass): a full-screen
// triangle that reads that pass's depth at texture slot 0, finds the point of each pixel in view space and asks where the previous camera saw
// it. The sky, which no geometry wrote, is endlessly far: its direction alone is taken, so only the camera's turn moves it.

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"
#include "Motion.slangh"
#include "FullScreen.slangh"

// CameraMotionConstants of Renderer3DConstants.h
struct FrameConstants {
    float4x4 previousFromView;  // from the view space of this picture to the clip space of the previous one
    SceneDepthConstants camera;
    float4 jitter;  // xy: how far the lit pass drew from where it would without jitter, as a share of the picture
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D sceneDepth;

// One return, no early one (Fxaa.slang says why)
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float depth = StoredDepth(sceneDepth, input.uv);
    // Where this pixel's point is on the picture without jitter, which the motion goes by
    const float2 uv = input.uv - frame.jitter.xy;
    // w = 0 makes the point a direction, which the translation between the cameras does not move
    const float4 view = float4(ViewPosition(uv, depth, frame.camera), depth < 1.0 ? 1.0 : 0.0);
    return float4(MotionFrom(uv, mul(frame.previousFromView, view)), 0.0, 1.0);
}
