// The stock sprite material `SpriteGrayscale`: the picture, tint included, drained of its colour

#include "Sprite2D.slangh"

struct DrawConstants {
    float amount;  // the share of gray, plus the sprite's values.x
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

// How bright the eye takes each channel of a linear colour to be (Rec. 709)
static const float3 kLuminance = float3(0.2126, 0.7152, 0.0722);

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    const float4 texel = sprite.Sample(input.uv) * input.color;
    const float gray = dot(texel.rgb, kLuminance);
    return float4(lerp(texel.rgb, float3(gray), saturate(draw.amount + input.values.x)), texel.a);
}
