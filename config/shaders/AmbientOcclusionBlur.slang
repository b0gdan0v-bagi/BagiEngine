// The blur of the ambient occlusion (the ShaderId "AmbientOcclusionBlur", AmbientOcclusionPass): a full-screen triangle of the picture's size
// that reads the depth of the pre-pass at texture slot 0 and the occlusion at slot 1 and writes the mean of the 4 x 4 occlusion texels around
// each pixel, which holds every turn of the occlusion pass's pattern once. A texel counts by how near the point it was worked out at lies to
// the tangent plane of the pixel's, so nothing bleeds across an edge and a slanted surface keeps its neighbours. It is the upsample too.

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"
#include "AmbientOcclusion.slangh"

BAGI_TEXTURE(1) Sampler2D occlusion;

static const float kPlaneTolerance = 0.02;  // of the view distance: a point this far off the tangent plane is another surface's

// Level 0 by name: a tap may sit behind a branch
float Occlusion(float2 at) {
    return occlusion.SampleLevel((at + 0.5) / frame.target.xy, 0.0).r;
}

// One return, no early one (Fxaa.slang says why)
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.camera.texel.xy;
    const float2 pixel = floor(input.uv / texel);
    const float2 uv = (pixel + 0.5) * texel;
    const float depth = StoredDepth(sceneDepth, uv);
    float lit = 1.0;
    if (depth < 1.0) {
        const float3 center = ViewPosition(uv, depth, frame.camera);
        const float3 normal = ViewNormal(sceneDepth, uv, depth, frame.camera);
        const float tolerance = kPlaneTolerance * -center.z;
        const float2 own = floor(pixel / frame.params.w);
        const float2 last = frame.target.xy - 1.0;
        float sum = 0.0;
        float weights = 0.0;
        for (int y = -1; y <= 2; ++y) {
            for (int x = -1; x <= 2; ++x) {
                const float2 at = clamp(own + float2(x, y), float2(0.0, 0.0), last);
                const float2 tapUv = DepthUv(at);
                const float tapDepth = StoredDepth(sceneDepth, tapUv);
                if (tapDepth < 1.0) {
                    const float off = abs(dot(ViewPosition(tapUv, tapDepth, frame.camera) - center, normal));
                    const float weight = saturate(1.0 - off / tolerance);
                    sum += weight * Occlusion(at);
                    weights += weight;
                }
            }
        }
        // A sliver that no texel of the window lies on takes its own
        lit = weights > 0.0 ? sum / weights : Occlusion(own);
    }
    return float4(lit, lit, lit, 1.0);
}
