// The colour grade pass of the LDR chain (the ShaderIds "ColorGradeLut", "ColorGradeVignette" and "ColorGradeLutVignette", LdrChain): a
// full-screen triangle that reads the display picture at texture slot 0 (linear light, the sampler decoded the 8-bit sRGB) and, with
// GRADE_LUT, a lookup table at slot 1; it writes linear light with alpha 1 (the target encodes sRGB).
//
// GRADE_LUT: the table is a strip of N slices of N x N colours side by side (width N * N, height N); slice = blue, x in a slice = red, row
// = green, row 0 (the top of the file) is green 0. It is a data texture, so the lookup is made on sRGB values and interpolated linearly in
// that space: a table that is linear in the sRGB values is reproduced exactly between its nodes. The two slices around the blue value are
// read with the sample inset by half a texel inside the slice (the sampler never mixes in the neighbour slice) and mixed by the fraction
// of the blue value; the technique is the one of the strip LUTs of 3D colour grading (GPU Gems 2, chapter 24, "Using Lookup Tables to
// Accelerate Color Transformations"), here without a 3D texture, which the weakest target lacks.
// GRADE_VIGNETTE: darkens towards the edges by a smoothstep of the distance from the centre of the picture.

#include "ShaderBindings.slangh"
#include "Srgb.slangh"

#if !defined(GRADE_LUT) && !defined(GRADE_VIGNETTE)
#error "ColorGrade.slang needs GRADE_LUT, GRADE_VIGNETTE or both"
#endif

// GradeConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4 params;  // x: the size of the table N (the side of one slice in texels), y: how much of the table is used, 0 to 1,
                    // z: the strength of the vignette, 0 to 1, w: its radius, 0 to 1 (a share of the distance to the corner)
    float4 shape;   // x: the aspect ratio of the output, width over height
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D source;
#if defined(GRADE_LUT)
BAGI_TEXTURE(1) Sampler2D lut;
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

#if defined(GRADE_LUT)

// The colour (sRGB values, 0 to 1) the table gives for @p color
float3 LookUp(float3 color) {
    const float size = frame.params.x;
    const float blue = color.b * (size - 1.0);
    const float slice0 = floor(blue);
    const float slice1 = min(slice0 + 1.0, size - 1.0);
    // The centre of the red and green texels of a slice, so no sample leaves its slice
    const float inSliceX = color.r * (size - 1.0) + 0.5;
    const float v = (color.g * (size - 1.0) + 0.5) / size;
    const float3 low = lut.SampleLevel(float2((slice0 * size + inSliceX) / (size * size), v), 0.0).rgb;
    const float3 high = lut.SampleLevel(float2((slice1 * size + inSliceX) / (size * size), v), 0.0).rgb;
    return lerp(low, high, blue - slice0);
}

#endif

#if defined(GRADE_VIGNETTE)

// 1 at the centre and out to the radius, 1 - strength at the corners; a circle on the screen whatever the aspect ratio
float VignetteFactor(float2 uv) {
    const float2 scale = float2(frame.shape.x, 1.0);
    const float distanceFromCentre = length((uv - 0.5) * scale) / length(0.5 * scale);
    const float radius = frame.params.w;
    const float t = saturate((distanceFromCentre - radius) / max(1.0 - radius, 1e-5));
    return 1.0 - frame.params.z * (t * t * (3.0 - 2.0 * t));
}

#endif

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    float3 color = source.SampleLevel(input.uv, 0.0).rgb;
#if defined(GRADE_LUT)
    const float3 encoded = saturate(LinearToSrgb(color));
    color = SrgbToLinear(lerp(encoded, LookUp(encoded), frame.params.y));
#endif
#if defined(GRADE_VIGNETTE)
    color *= VignetteFactor(input.uv);
#endif
    return float4(color, 1.0);
}
