// The motion blur passes of the post chain (the ShaderIds "MotionBlurTileX", "MotionBlurTileY", "MotionBlurNeighbors" and "MotionBlurGather",
// MotionBlurChain): the reconstruction filter of McGuire et al. 2012 with the second direction of Guertin et al. 2014.
//
// The two tile passes find the longest half streak of each tile of the picture, along x and then along y, and the third the longest of the
// tiles around each, so that a streak reaches past the silhouette that makes it. The gather takes taps along that direction and along the
// pixel's own in turn. A tap counts when it is in front and its streak reaches the pixel, or behind and the pixel's streak reaches it. It
// counts once, not once for each: so an edge is half of either side at its place, over a moving surface and over a still one. The taps are
// placed by a pattern of the pixel's position, never of time, so a moment drawn again has the same bytes.
//
// Every pipeline blends by the alpha it writes, which is 1: the colour is stored as it is. Every texture is read at texel centres. The gather
// adds up the differences from the pixel's own colour, so that a pixel no other one counts for keeps its bytes. A fragment entry returns once
// (Fxaa.slang says why).

#include "ShaderBindings.slangh"
#include "Finite.slangh"
#include "SceneDepth.slangh"
#include "Motion.slangh"
#include "MotionBlur.slangh"

// MotionBlurConstants of Renderer3DConstants.h: the bytes arrive as they are
struct FrameConstants {
    SceneDepthConstants camera;  // texel.xy: one texel of the picture (the HDR target, the motion and the depth) in UV
    float4 shutter;              // xy: pixels of the half streak per unit of motion, z: the longest half streak, w: the side of a tile
    float4 tileTexel;            // xy: one texel of the tile targets in UV (the target of the first tile pass has the picture's rows)
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;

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

// The one of two half streaks that is longer; the first of two alike
float2 Longer(float2 first, float2 second) {
    float2 longer = first;
    if (dot(second, second) > dot(first, first)) {
        longer = second;
    }
    return longer;
}

#if defined(MOTION_BLUR_TILE_X)

BAGI_TEXTURE(0) Sampler2D motionVectors;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.camera.texel.xy;
    const float last = floor(1.0 / texel.x + 0.5) - 0.5;  // the centre of the last column: the last tile may reach past it
    const float first = floor(input.uv.x / frame.tileTexel.x) * frame.shutter.w + 0.5;
    const int count = int(frame.shutter.w);
    float2 longest = float2(0.0, 0.0);
    for (int i = 0; i < count; ++i) {
        const float2 uv = float2(min(first + float(i), last) * texel.x, input.uv.y);
        longest = Longer(longest, HalfStreak(motionVectors.SampleLevel(uv, 0.0).rg, frame.shutter.xy, frame.shutter.z));
    }
    return float4(longest, 0.0, 1.0);
}

#elif defined(MOTION_BLUR_TILE_Y)

BAGI_TEXTURE(0) Sampler2D columns;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float texel = frame.camera.texel.y;
    const float last = floor(1.0 / texel + 0.5) - 0.5;
    const float first = floor(input.uv.y / frame.tileTexel.y) * frame.shutter.w + 0.5;
    const int count = int(frame.shutter.w);
    float2 longest = float2(0.0, 0.0);
    for (int i = 0; i < count; ++i) {
        const float2 uv = float2(input.uv.x, min(first + float(i), last) * texel);
        longest = Longer(longest, columns.SampleLevel(uv, 0.0).rg);
    }
    return float4(longest, 0.0, 1.0);
}

#elif defined(MOTION_BLUR_NEIGHBORS)

BAGI_TEXTURE(0) Sampler2D tiles;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    float2 longest = float2(0.0, 0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            // Clamped to the edge outside the picture
            const float2 uv = input.uv + float2(float(x), float(y)) * frame.tileTexel.xy;
            longest = Longer(longest, tiles.SampleLevel(uv, 0.0).rg);
        }
    }
    return float4(longest, 0.0, 1.0);
}

#elif defined(MOTION_BLUR_GATHER)

BAGI_TEXTURE(0) Sampler2D source;
BAGI_TEXTURE(1) Sampler2D neighbors;
BAGI_TEXTURE(2) Sampler2D motionVectors;
BAGI_TEXTURE(3) Sampler2D sceneDepth;

static const int kTaps = 15;
// Two view depths that differ by less than this share of the pixel's are of one surface
static const float kDepthTolerance = 0.05;
// A half streak below this many pixels is no streak
static const float kStill = 0.5;
// The weight of the pixel's own colour times its half streak in pixels. A still pixel then weighs a quarter of the taps, as much as those of a
// surface whose streak just reaches it (half of the taps, at half their weight on average), so at its outline that surface covers half of it
static const float kOwnShare = float(kTaps) / 8.0;

// Interleaved gradient noise (Jimenez), -0.5 to 0.5: it moves the taps of neighbouring pixels apart
float PixelPattern(float2 pixel) {
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))) - 0.5;
}

// How much a streak of the half length `reach` (at least kStill) covers what lies `distance` away along it, falling off to nothing at its end
float Cone(float distance, float reach) {
    return saturate(1.0 - distance / reach);
}

float2 MotionStreak(float2 uv) {
    return HalfStreak(motionVectors.SampleLevel(uv, 0.0).rg, frame.shutter.xy, frame.shutter.z);
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.camera.texel.xy;
    const float2 size = floor(1.0 / texel + 0.5);
    const float2 pixel = floor(input.uv / texel) + 0.5;
    const float2 uv = pixel * texel;
    const float3 center = HoldHdr(source.SampleLevel(uv, 0.0).rgb);
    const float2 tile = floor(pixel / frame.shutter.w);
    const float2 neighbor = neighbors.SampleLevel((tile + 0.5) * frame.tileTexel.xy, 0.0).rg;
    const float neighborLength = length(neighbor);

    float3 color = center;
    if (neighborLength > kStill) {
        const float2 own = MotionStreak(uv);
        const float ownLength = max(length(own), kStill);
        const float2 ownDirection = own / ownLength;
        const float2 neighborDirection = neighbor / neighborLength;
        const float depth = LinearViewDepth(StoredDepth(sceneDepth, uv), frame.camera);
        const float tolerance = kDepthTolerance * depth;
        const float shift = PixelPattern(pixel);

        float3 sum = float3(0.0, 0.0, 0.0);   // of the differences from the pixel's colour
        float total = kOwnShare / ownLength;  // the pixel's own share: the less the faster it is
        for (int i = 0; i < kTaps; ++i) {
            const float along = (float(i) + 0.5 + shift) / float(kTaps) * 2.0 - 1.0;
            // Every other tap follows the pixel's own motion, where it has one
            float2 direction = neighborDirection;
            if (i % 2 == 1 && ownLength > kStill) {
                direction = ownDirection;
            }
            const float2 at = clamp(floor(pixel + direction * (along * neighborLength)) + 0.5, float2(0.5, 0.5), size - 0.5);
            const float distance = length(at - pixel);
            if (distance > 0.0) {
                const float2 tapUv = at * texel;
                const float2 tap = MotionStreak(tapUv);
                const float tapLength = max(length(tap), kStill);
                const float tapDepth = LinearViewDepth(StoredDepth(sceneDepth, tapUv), frame.camera);
                const float front = saturate(1.0 - (tapDepth - depth) / tolerance);
                const float behind = saturate(1.0 - (depth - tapDepth) / tolerance);
                // A streak covers what lies along it, not what lies beside it
                const float2 line = (at - pixel) / distance;
                const float ownAlong = abs(dot(ownDirection, line));
                const float tapAlong = abs(dot(tap / tapLength, line));
                const float weight = max(front * Cone(distance, tapLength) * tapAlong, behind * Cone(distance, ownLength) * ownAlong);
                sum += (HoldHdr(source.SampleLevel(tapUv, 0.0).rgb) - center) * weight;
                total += weight;
            }
        }
        color = center + sum / total;
    }
    return float4(color, 1.0);
}

#else
#error "MotionBlur.slang needs MOTION_BLUR_TILE_X, MOTION_BLUR_TILE_Y, MOTION_BLUR_NEIGHBORS or MOTION_BLUR_GATHER"
#endif
