// The stock sprite material `SpriteFlash`: the picture painted over with one colour, its shape kept

#include "Sprite2D.slangh"

struct DrawConstants {
    float4 color;  // its alpha scales the share
    float amount;  // the share of the colour, plus the sprite's values.x
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    const float4 texel = sprite.Sample(input.uv) * input.color;
    const float share = saturate(draw.amount + input.values.x) * draw.color.a;
    return float4(lerp(texel.rgb, draw.color.rgb, share), texel.a);
}
