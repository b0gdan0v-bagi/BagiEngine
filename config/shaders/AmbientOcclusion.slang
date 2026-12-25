// The occlusion pass (the ShaderId "AmbientOcclusion", AmbientOcclusionPass): a full-screen triangle that reads the depth of the pre-pass at
// texture slot 0 and writes the share of the ambient light that reaches each point, 1 for all of it and where no geometry is, as linear light
// (the target encodes sRGB, the sampler decodes it).
//
// An obscurance estimate: taps on a spiral around the pixel, each counted by how far above the tangent plane of the point it lies and dropped
// with its distance. The spiral is turned by a fixed 4 x 4 pattern of the screen, which the blur's window of that size evens out; nothing of it
// depends on the time, so a still picture stays still.

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"
#include "AmbientOcclusion.slangh"

static const float kMaxReachShare = 0.15;  // of the picture's height: the farthest tap, so that a near point scatters no taps over the screen
static const float kSpiralTurns = 3.0;
static const float kAngleBias = 0.1;  // of the sine above the tangent plane: what rounding lifts off a flat surface occludes nothing
static const float kIntensity = 4.0;  // a corner hides only about a quarter of a hemisphere from the taps; high, so that a contact reads and strength only turns it down
static const float kTwoPi = 6.283185307;

uint Bayer2(uint2 cell) {
    return (2u * cell.x + 3u * cell.y) & 3u;
}

// The place of a texel of the occlusion target in the 4 x 4 pattern, 0 to 15, neighbours far apart
uint PatternOrder(uint2 at) {
    return 4u * Bayer2(at & 1u) + Bayer2((at >> 1u) & 1u);
}

// One return, no early one (Fxaa.slang says why)
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 at = floor(input.uv * frame.target.xy);
    const float2 texel = frame.camera.texel.xy;
    const float2 uv = DepthUv(at);
    const float depth = StoredDepth(sceneDepth, uv);
    float lit = 1.0;
    if (depth < 1.0) {
        const float3 center = ViewPosition(uv, depth, frame.camera);
        const float3 normal = ViewNormal(sceneDepth, uv, depth, frame.camera);
        const float radius = frame.params.x;
        // The radius in depth texels at the point's distance
        const float reach = min(radius * 0.5 / (frame.camera.projection.z * texel.y * -center.z), kMaxReachShare / texel.y);
        const uint order = PatternOrder(uint2(at));
        const float turn = float(order) / 16.0;
        // Another order of the same sixteen steps, so that the radii of the taps differ between neighbours too
        const float shift = (float((order * 7u) & 15u) + 0.5) / 16.0;
        const int taps = int(frame.params.z);
        float occlusion = 0.0;
        for (int i = 0; i < taps; ++i) {
            const float along = (float(i) + shift) / float(taps);
            const float angle = kTwoPi * (along * kSpiralTurns + turn);
            // At least a texel out, so that no tap is the point itself
            const float2 offset = float2(cos(angle), sin(angle)) * (1.0 + along * max(reach - 1.0, 0.0));
            const float2 tapUv = (floor(uv / texel + offset) + 0.5) * texel;
            if (all(tapUv >= 0.0) && all(tapUv <= 1.0)) {
                const float tapDepth = StoredDepth(sceneDepth, tapUv);
                if (tapDepth < 1.0) {
                    const float3 to = ViewPosition(tapUv, tapDepth, frame.camera) - center;
                    const float lengthSquared = dot(to, to);
                    if (lengthSquared > 0.0) {
                        const float above = max(dot(to, normal) / sqrt(lengthSquared) - kAngleBias, 0.0);
                        // Nothing past the radius: what stands far in front does not darken what is behind it
                        occlusion += above * saturate(1.0 - lengthSquared / (radius * radius));
                    }
                }
            }
        }
        lit = 1.0 - frame.params.y * saturate(occlusion * kIntensity / float(taps));
    }
    return float4(lit, lit, lit, 1.0);
}
