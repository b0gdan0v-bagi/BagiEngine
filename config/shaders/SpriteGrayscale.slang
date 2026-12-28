// The stock sprite material `SpriteGrayscale`: the picture, tint included, drained of its colour

#include "Sprite2D.slangh"
#include "MathConstants.slangh"

struct DrawConstants {
    float amount;  // the share of gray, plus the sprite's values.x
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    const float4 texel = sprite.Sample(input.uv) * input.color;
    const float gray = dot(texel.rgb, kBagiLumaWeights);
    return float4(lerp(texel.rgb, float3(gray), saturate(draw.amount + input.values.x)), texel.a);
}
