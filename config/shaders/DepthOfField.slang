// The depth of field passes of the post chain (the ShaderIds "DepthOfFieldPrefilter", "DepthOfFieldGather", "DepthOfFieldFill" and
// "DepthOfFieldComposite", DepthOfFieldChain): a layered scatter-as-gather over half size targets.
//
// The prefilter makes a half size colour with the signed circle of confusion. The gather takes a disk of taps around each half texel: a tap
// counts only where its own blur reaches, and the blur of a tap behind the texel's surface is cut to the texel's, so a blurred background
// does not spread over what is in front of it. What is before the focus is gathered apart from what is behind, and the far side takes
// nothing of a sharper, nearer tap, so a sharp object gets no halo. The fill closes the gaps between the taps, and the composite blends the
// result into the HDR target, taking of the half texels those whose circle of confusion agrees with the full pixel's.
//
// The device has no blend that replaces, and these pipelines blend by the alpha they write. Over a cleared target (zeros) a colour divided by
// alpha and that alpha are stored as the colour and the alpha, for any alpha but 0; so what a half size target keeps in alpha is biased away
// from 0: 2 + coc / maxBlur in the prefiltered one, 1 + near coverage in the gathered and the filled ones (Encode/Decode below).
//
// Every texture is read at texel centres: a filtered read would mix a sharp texel with a blurred one. A fragment entry returns once
// (Fxaa.slang says why).

#include "ShaderBindings.slangh"
#include "Finite.slangh"
#include "SceneDepth.slangh"
#include "DepthOfField.slangh"

// DepthOfFieldConstants of Renderer3DConstants.h: the bytes arrive as they are
struct FrameConstants {
    SceneDepthConstants camera;  // texel.xy: one texel of the HDR target and of the depth in UV
    float4 lens;                 // xyz: the lens of DepthOfField.slangh
    float4 halfTexel;            // xy: one texel of the half size targets in UV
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

// What a shader returns for the blend to store (color, alpha); alpha is not 0
float4 Stored(float3 color, float alpha) {
    return float4(color / alpha, alpha);
}

float EncodeCoc(float coc) {
    return 2.0 + coc / frame.lens.z;
}

float DecodeCoc(float alpha) {
    return (alpha - 2.0) * frame.lens.z;
}

// The centre of the half texel that holds the pixel of this UV
float2 HalfCentre(float2 uv) {
    return floor(uv / frame.halfTexel.xy) + 0.5;
}

// How much a half texel of the circle of confusion `coc` belongs to the surface of `own`: the fill and the composite take no other colour
float Agreement(float coc, float own) {
    return saturate(1.0 - abs(coc - own) / max(1.0, 0.5 * abs(own)));
}

#if defined(DOF_PREFILTER)

BAGI_TEXTURE(0) Sampler2D source;
BAGI_TEXTURE(1) Sampler2D sceneDepth;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.camera.texel.xy;
    const float2 last = floor(1.0 / texel + 0.5) - 0.5;  // the centre of the last full pixel: an odd side has half a texel outside
    const float2 first = floor(input.uv / frame.halfTexel.xy) * 2.0 + 0.5;
    float3 color[4];
    float coc[4];
    float nearest = frame.lens.z;
    for (int i = 0; i < 4; ++i) {
        const float2 uv = min(first + float2(float(i % 2), float(i / 2)), last) * texel;
        color[i] = HoldHdr(source.SampleLevel(uv, 0.0).rgb);
        coc[i] = StoredCircleOfConfusion(StoredDepth(sceneDepth, uv), frame.camera, frame.lens.xyz);
        nearest = min(nearest, coc[i]);
    }
    // One layer, never an average of a sharp foreground with a far background: the nearest pixel and those within a pixel of its blur
    float3 sum = float3(0.0, 0.0, 0.0);
    float total = 0.0;
    for (int i = 0; i < 4; ++i) {
        const float weight = saturate(1.0 - (coc[i] - nearest));
        sum += color[i] * weight;
        total += weight;
    }
    return Stored(sum / total, EncodeCoc(nearest));
}

#elif defined(DOF_GATHER)

BAGI_TEXTURE(0) Sampler2D prefiltered;

static const int kTaps = 48;
static const float kGoldenAngle = 2.39996323;

// A point of a disk of radius 1 covered evenly by the taps (Vogel's spiral)
float2 Tap(int index) {
    const float radius = sqrt((float(index) + 0.5) / float(kTaps));
    const float angle = float(index) * kGoldenAngle;
    return float2(cos(angle), sin(angle)) * radius;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 centre = HalfCentre(input.uv);
    const float4 own = prefiltered.SampleLevel(centre * frame.halfTexel.xy, 0.0);
    const float ownCoc = DecodeCoc(own.a);
    // Radii of the taps are in half texels, circles of confusion in full pixels
    const float ownRadius = abs(ownCoc) * 0.5;
    const float tolerance = max(1.0, 0.25 * abs(ownCoc));

    // How far to gather: the texel's own blur, or that of something before the focus that reaches it from further off
    float radius = ownRadius;
    const float maxRadius = frame.lens.z * 0.5;
    for (int i = 0; i < kTaps; i += 2) {
        const float2 at = floor(centre + Tap(i) * maxRadius) + 0.5;
        const float coc = DecodeCoc(prefiltered.SampleLevel(at * frame.halfTexel.xy, 0.0).a);
        if (coc < 0.0 && 1.0 - coc * 0.5 >= length(at - centre)) {
            radius = max(radius, -coc * 0.5);
        }
    }

    float3 behindSum = float3(0.0, 0.0, 0.0);
    float behindWeight = 0.0;
    float3 nearSum = float3(0.0, 0.0, 0.0);
    float nearWeight = 0.0;
    float nearCoverage = 0.0;
    if (radius > 0.25) {
        const float tapArea = radius * radius / float(kTaps);
        for (int i = 0; i < kTaps; ++i) {
            const float2 at = floor(centre + Tap(i) * radius) + 0.5;
            const float4 tap = prefiltered.SampleLevel(at * frame.halfTexel.xy, 0.0);
            const float coc = DecodeCoc(tap.a);
            const float tapRadius = abs(coc) * 0.5;
            const float distance = length(at - centre);
            const bool farther = coc > ownCoc + tolerance;

            // What a pixel behind the focus is blurred with, or what shows through the edge of one before it
            float weight = 0.0;
            if (ownCoc >= 0.0) {
                const float agrees = saturate((coc - ownCoc) / tolerance + 2.0);
                weight = agrees * saturate(coc - 0.5) * saturate(min(tapRadius, ownRadius) - distance + 1.0);
            } else if (farther) {
                weight = saturate(ownRadius - distance + 1.0);
            }
            behindSum += tap.rgb * weight;
            behindWeight += weight;

            if (coc < 0.0) {
                const float reach = farther ? min(tapRadius, ownRadius) : tapRadius;
                const float covers = saturate(reach - distance + 1.0) * BlurShare(coc);
                // A tap's share of the pixel is its area over the area it is spread over, never more than the whole tap
                const float share = covers / max(reach * reach, max(tapArea, 1.0e-4));
                nearSum += tap.rgb * share;
                nearWeight += share;
                nearCoverage += share * tapArea;
            }
        }
    }

    const float coverage = saturate(nearCoverage);
    float3 nearColor = own.rgb;
    if (nearWeight > 0.0) {
        nearColor = nearSum / nearWeight;
    }
    float3 behindColor = ownCoc < 0.0 ? nearColor : own.rgb;
    if (behindWeight > 0.0) {
        behindColor = behindSum / behindWeight;
    }
    // Mixed so that the composite, which blends this over the sharp pixel by its share and the coverage together, gets each part right
    const float behindPart = (1.0 - coverage) * BlurShare(ownCoc);
    float3 color = behindColor;
    if (behindPart + coverage > 0.0) {
        color = (behindColor * behindPart + nearColor * coverage) / (behindPart + coverage);
    }
    return Stored(color, 1.0 + coverage);
}

#elif defined(DOF_FILL)

BAGI_TEXTURE(0) Sampler2D gathered;
BAGI_TEXTURE(1) Sampler2D prefiltered;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 centre = HalfCentre(input.uv);
    const float4 own = gathered.SampleLevel(centre * frame.halfTexel.xy, 0.0);
    const float ownCoc = DecodeCoc(prefiltered.SampleLevel(centre * frame.halfTexel.xy, 0.0).a);
    // The taps of the gather lie further apart the larger the radius: the tent steps with it
    const float ownRadius = max(abs(ownCoc), own.a > 1.0 ? frame.lens.z : 0.0) * 0.5;
    const float spread = max(1.0, floor(ownRadius * 0.12 + 0.5));

    float3 sum = float3(0.0, 0.0, 0.0);
    float total = 0.0;
    float coverage = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const float2 uv = (centre + float2(float(x), float(y)) * spread) * frame.halfTexel.xy;
            const float4 texel = gathered.SampleLevel(uv, 0.0);
            const float coc = DecodeCoc(prefiltered.SampleLevel(uv, 0.0).a);
            const float tent = float((2 - abs(x)) * (2 - abs(y))) / 16.0;
            const float covered = texel.a - 1.0;
            coverage += covered * tent;
            // A texel's colour counts by how much of a pixel it will take, and only from its own side of a silhouette
            const float share = covered + BlurShare(coc) * (1.0 - covered);
            const float agrees = Agreement(coc, ownCoc);
            sum += texel.rgb * (tent * share * agrees);
            total += tent * share * agrees;
        }
    }
    float3 color = own.rgb;
    if (total > 0.0) {
        color = sum / total;
    }
    return Stored(color, 1.0 + saturate(coverage));
}

#elif defined(DOF_COMPOSITE)

BAGI_TEXTURE(0) Sampler2D filled;
BAGI_TEXTURE(1) Sampler2D prefiltered;
BAGI_TEXTURE(2) Sampler2D sceneDepth;

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 texel = frame.camera.texel.xy;
    const float2 pixel = floor(input.uv / texel) + 0.5;
    const float coc = StoredCircleOfConfusion(StoredDepth(sceneDepth, pixel * texel), frame.camera, frame.lens.xyz);
    // Half texel i covers the full pixels 2i and 2i + 1
    const float2 position = pixel * 0.5 - 0.5;
    const float2 base = floor(position);
    const float2 part = position - base;

    float3 sum = float3(0.0, 0.0, 0.0);
    float total = 0.0;
    float3 nearSum = float3(0.0, 0.0, 0.0);
    float nearTotal = 0.0;
    float coverage = 0.0;
    for (int i = 0; i < 4; ++i) {
        const float2 offset = float2(float(i % 2), float(i / 2));
        const float2 uv = (base + offset + 0.5) * frame.halfTexel.xy;
        const float4 blurred = filled.SampleLevel(uv, 0.0);
        const float halfCoc = DecodeCoc(prefiltered.SampleLevel(uv, 0.0).a);
        const float2 sides = lerp(1.0 - part, part, offset);
        const float bilinear = sides.x * sides.y;
        const float covered = blurred.a - 1.0;
        coverage += bilinear * covered;
        nearSum += blurred.rgb * (bilinear * covered);
        nearTotal += bilinear * covered;
        // Plain bilinear would bleed a sharp object into the blur beside it by a pixel or two. A texel before the focus holds what shows
        // through its edge mixed in already, which a sharp pixel would get twice: it takes the texels beside it, which hold the blur alone
        const float share = covered + BlurShare(halfCoc) * (1.0 - covered);
        const float agrees = Agreement(halfCoc, coc);
        sum += blurred.rgb * (bilinear * share * agrees);
        total += bilinear * share * agrees;
    }

    float3 color = float3(0.0, 0.0, 0.0);
    float factor = 0.0;
    if (total > 0.0) {
        color = sum / total;
        const float ownShare = BlurShare(coc);
        factor = coverage + ownShare * (1.0 - coverage);
    } else if (nearTotal > 0.0) {
        color = nearSum / nearTotal;
        factor = coverage;
    }
    return float4(color, saturate(factor));
}

#else
#error "DepthOfField.slang needs DOF_PREFILTER, DOF_GATHER, DOF_FILL or DOF_COMPOSITE"
#endif
