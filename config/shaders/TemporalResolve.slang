// The blend of the temporal anti-aliasing (the ShaderId "TemporalResolve", TemporalChain): this picture, drawn through a jittered camera, over
// the history of the pictures before it, which is followed to where each pixel was by the motion vectors. It writes the history of this picture.
//
// What the history says is held within the colours around the pixel (mean and spread in YCoCg), so what has gone or changed leaves no trail. It
// is given up where the previous depth shows that everything at that place was nearer than what is seen now: it was hidden then.
//
// A thing thinner than a pixel is hit by the jitter in one picture and missed in the next, where nothing around the pixel has its colour and the
// hold would take it away again. So a pixel that stands out from both its sides is remembered for a whole jitter cycle (the alpha of the
// history), and while it is, its history is not held. That is only for what stands still or is moved by the camera alone, and slowly on screen:
// a thing that moves by itself would leave a trail of its own length.
//
// The history's alpha is 1 plus what is left of that memory, 0 to 1. The device has no blend that replaces, and this pipeline blends by the alpha
// it writes: over a cleared target a colour divided by alpha and that alpha are stored as the colour and the alpha.
//
// A fragment entry returns once (Fxaa.slang says why).

#include "ShaderBindings.slangh"
#include "SceneDepth.slangh"
#include "Motion.slangh"
#include "Temporal.slangh"

// TemporalResolveConstants of Renderer3DConstants.h
struct FrameConstants {
    float4x4 previousFromView;  // from the view space of this picture to the clip space of the previous one
    SceneDepthConstants camera;
    float4 previousPlanes;  // x: the near plane of the previous camera, y: its far plane
    float4 jitter;          // xy: how far this picture is drawn from where it would be, zw: the previous one, as shares of the picture
    float4 blend;           // x: the weight of this picture, y: 1 with a history, z: what a memory loses at each moment
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D currentColor;
BAGI_TEXTURE(1) Sampler2D history;
BAGI_TEXTURE(2) Sampler2D motion;
BAGI_TEXTURE(3) Sampler2D sceneDepth;
BAGI_TEXTURE(4) Sampler2D previousDepth;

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

static const float kClipSpreads = 1.25;     // the history may lie this many standard deviations from the mean around the pixel
static const float kReactiveWeight = 0.8;   // the weight of this picture where all of the pixel is reactive
static const float kDepthTolerance = 0.05;  // a share of the view depth
static const float kRidgeContrast = 0.1;    // how far a thin thing stands out: a share of the brightest of the three and a floor
static const float kRidgeFloor = 0.02;
static const float kMemoryReach = 0.05;     // the least share of a tap at which a memory is taken over

float3 ToYCoCg(float3 c) {
    return float3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

float3 FromYCoCg(float3 c) {
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float3 HistoryTap(float2 uv) {
    return history.SampleLevel(uv, 0.0).rgb;
}

// The history at `uv` by a Catmull-Rom filter in five bilinear taps, which blurs far less over many moments than one tap; at the centre of a
// texel it is that texel
float3 SharpHistory(float2 uv, float2 texel) {
    const float2 position = uv / texel;
    const float2 centre = floor(position - 0.5) + 0.5;
    const float2 f = position - centre;
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const float2 w3 = f * f * (-0.5 + 0.5 * f);
    const float2 middle = w1 + w2;
    const float2 first = (centre - 1.0) * texel;
    const float2 inner = (centre + w2 / middle) * texel;
    const float2 last = (centre + 2.0) * texel;

    const float weights[5] = {middle.x * w0.y, w0.x * middle.y, middle.x * middle.y, w3.x * middle.y, middle.x * w3.y};
    float3 sum = HistoryTap(float2(inner.x, first.y)) * weights[0];
    sum += HistoryTap(float2(first.x, inner.y)) * weights[1];
    sum += HistoryTap(inner) * weights[2];
    sum += HistoryTap(float2(last.x, inner.y)) * weights[3];
    sum += HistoryTap(float2(inner.x, last.y)) * weights[4];
    return max(sum / (weights[0] + weights[1] + weights[2] + weights[3] + weights[4]), 0.0);
}

// What is left of the memory at `uv`: the most of the texels a bilinear tap there would take. A share of each would fade a memory that moves
// across the pixels long before its cycle is over
float Remembered(float2 uv, float2 texel) {
    const float2 position = uv / texel - 0.5;
    const float2 base = floor(position);
    const float2 part = position - base;
    float most = 0.0;
    for (int i = 0; i < 4; ++i) {
        const float2 offset = float2(float(i % 2), float(i / 2));
        const float2 sides = lerp(1.0 - part, part, offset);
        const float alpha = history.SampleLevel((base + offset + 0.5) * texel, 0.0).a;
        if (sides.x * sides.y > kMemoryReach) {
            most = max(most, alpha - 1.0);
        }
    }
    return most;
}

// Whether the middle of three lumas in a row stands out from both others
bool StandsOut(float middle, float before, float after) {
    const float threshold = kRidgeContrast * max(middle, max(before, after)) + kRidgeFloor;
    return min(middle - before, middle - after) > threshold || min(before - middle, after - middle) > threshold;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.camera.texel.xy;
    const float2 uv = (floor(input.uv / texel) + 0.5) * texel;

    // Of the 3 x 3 around the pixel: the colours, and the nearest surface, whose motion a silhouette goes by
    float3 sum = float3(0.0, 0.0, 0.0);
    float3 squares = float3(0.0, 0.0, 0.0);
    float lumas[9];
    float3 own = float3(0.0, 0.0, 0.0);
    float nearest = 1.0;
    float2 nearestUv = uv;
    for (int i = 0; i < 9; ++i) {
        const float2 at = uv + float2(float(i % 3 - 1), float(i / 3 - 1)) * texel;
        const float3 color = ToYCoCg(Compress(currentColor.SampleLevel(at, 0.0).rgb));
        sum += color;
        squares += color * color;
        lumas[i] = color.x;
        if (i == 4) {
            own = color;
        }
        const float depth = StoredDepth(sceneDepth, at);
        if (depth < nearest) {
            nearest = depth;
            nearestUv = at;
        }
    }

    const float2 moved = motion.SampleLevel(nearestUv, 0.0).rg;
    const float reactive = saturate(motion.SampleLevel(uv, 0.0).b);
    const float2 previousUv = uv - moved;
    // w = 0 makes the point a direction: the sky is endlessly far
    const float4 view = float4(ViewPosition(nearestUv - frame.jitter.xy, nearest, frame.camera), nearest < 1.0 ? 1.0 : 0.0);
    const float4 previousClip = mul(frame.previousFromView, view);

    bool followed = frame.blend.y > 0.5 && all(previousUv >= 0.0) && all(previousUv <= 1.0);
    if (followed) {
        // Hidden then: every depth around where it was is nearer than what is seen now would have been. One that is not is enough, so a thin
        // thing, which the jitter hits and misses, takes no history away
        SceneDepthConstants before = frame.camera;
        before.projection.xy = frame.previousPlanes.xy;
        const float expected = nearest < 1.0 ? previousClip.w : frame.previousPlanes.y;
        const float2 drawn = (floor((previousUv + frame.jitter.zw) / texel) + 0.5) * texel;
        float farthest = 0.0;
        for (int i = 0; i < 9; ++i) {
            const float2 at = drawn + float2(float(i % 3 - 1), float(i / 3 - 1)) * texel;
            farthest = max(farthest, LinearViewDepth(StoredDepth(previousDepth, at), before));
        }
        followed = !(farthest < expected * (1.0 - kDepthTolerance));
    }

    const bool thin = StandsOut(lumas[4], lumas[3], lumas[5]) || StandsOut(lumas[4], lumas[1], lumas[7]) || StandsOut(lumas[4], lumas[0], lumas[8])
        || StandsOut(lumas[4], lumas[2], lumas[6]);
    // How far it moves on the screen, and how far of that the camera did not move it, in pixels
    const float onScreen = length(moved / texel);
    const float byItself = length((moved - MotionFrom(nearestUv - frame.jitter.xy, previousClip)) / texel);
    const float keeps = saturate(2.0 - onScreen) * saturate(2.0 - byItself * 4.0) * (1.0 - reactive);

    float3 color = own;
    float memory = thin && frame.blend.y > 0.5 ? 1.0 : 0.0;
    if (followed) {
        const float remembered = Remembered(previousUv, texel) - frame.blend.z;
        memory = max(memory, saturate(remembered));

        const float3 mean = sum / 9.0;
        const float3 spread = sqrt(max(squares / 9.0 - mean * mean, 0.0)) * kClipSpreads;
        const float3 past = ToYCoCg(Compress(SharpHistory(previousUv, texel)));
        // Towards the middle of the box, so that the hue stays
        const float3 offset = past - mean;
        const float3 units = abs(offset) / max(spread, 1.0e-5);
        const float most = max(units.x, max(units.y, units.z));
        const float3 held = most > 1.0 ? mean + offset / most : past;

        // Full while the memory has a moment left
        const float free = saturate(memory * keeps / max(frame.blend.z, 1.0e-3));
        const float weight = lerp(frame.blend.x, max(frame.blend.x, kReactiveWeight), reactive);
        color = lerp(lerp(held, past, free), own, weight);
    }
    const float alpha = 1.0 + memory * keeps;
    return float4(Expand(FromYCoCg(color)) / alpha, alpha);
}
