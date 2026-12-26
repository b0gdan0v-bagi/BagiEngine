// The stock sprite material `SpriteOutline`: a line of one colour around what is opaque, drawn into the transparent texels inside the sprite's
// rect. It does not grow the sprite, so the picture needs a transparent margin as wide as the line

#include "Sprite2D.slangh"

struct DrawConstants {
    float4 color;
    float width;  // in texels of the texture, plus the sprite's values.x
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

static const float kDiagonal = 0.70710678;
static const float2 kDirections[8] = { float2(1.0, 0.0), float2(kDiagonal, kDiagonal), float2(0.0, 1.0), float2(-kDiagonal, kDiagonal),
                                       float2(-1.0, 0.0), float2(-kDiagonal, -kDiagonal), float2(0.0, -1.0), float2(kDiagonal, -kDiagonal) };

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    uint textureWidth;
    uint textureHeight;
    sprite.GetDimensions(textureWidth, textureHeight);
    const float width = max(draw.width + input.values.x, 0.0);
    const float2 reach = width / float2(textureWidth, textureHeight);

    float around = 0.0;
    // Unrolled: the loop would stay one with a `break` in GLSL ES, where ANGLE on Direct3D 11 samples mip level 0 inside it
    [ForceUnroll]
    for (int i = 0; i < 8; ++i) {
        // Half way too: at the full width alone a part thinner than the line would be stepped over
        around = max(around, SampleSpriteInside(input, input.uv + kDirections[i] * reach).a);
        around = max(around, SampleSpriteInside(input, input.uv + kDirections[i] * reach * 0.5).a);
    }

    const float4 body = sprite.Sample(input.uv) * input.color;
    // The line lies under the picture, so it shows where that lets through
    const float line = width > 0.0 ? around * draw.color.a * input.color.a * (1.0 - body.a) : 0.0;
    const float alpha = body.a + line;
    return float4(lerp(body.rgb, draw.color.rgb, line / max(alpha, 1.0e-6)), alpha);
}
