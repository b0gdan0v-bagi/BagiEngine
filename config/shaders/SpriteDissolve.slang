// The stock sprite material `SpriteDissolve`: the picture burns away in patches of noise, with a lit edge around them. The noise lies over the
// picture, so it moves and scales with the sprite and is the same for an atlas sprite

#include "Sprite2D.slangh"

struct DrawConstants {
    float4 edgeColor;
    float amount;     // how much is gone, 0 to 1, plus the sprite's values.x
    float scale;      // noise cells across the picture
    float edgeWidth;  // of the lit edge, in noise values (0 to 1)
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

// 0 to below 1 for a grid point, without a sine, whose precision differs between GPUs
float Hash(float2 cell) {
    float3 mixed = frac(float3(cell.xyx) * 0.1031);
    mixed += dot(mixed, mixed.yzx + 33.33);
    return frac((mixed.x + mixed.y) * mixed.z);
}

float Noise(float2 place) {
    const float2 cell = floor(place);
    float2 blend = frac(place);
    blend = blend * blend * (3.0 - 2.0 * blend);
    const float upper = lerp(Hash(cell), Hash(cell + float2(1.0, 0.0)), blend.x);
    const float lower = lerp(Hash(cell + float2(0.0, 1.0)), Hash(cell + float2(1.0, 1.0)), blend.x);
    return lerp(upper, lower, blend.y);
}

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    const float4 texel = sprite.Sample(input.uv) * input.color;
    const float2 place = SpritePictureUv(input) * draw.scale;
    // A second octave of half the weight breaks up the round patches of one
    const float noise = (Noise(place) * 2.0 + Noise(place * 2.0)) / 3.0;
    // What is below `gone` is burnt. It starts an edge below the least noise, so nothing is lit at 0, and ends at the largest
    const float gone = lerp(-draw.edgeWidth, 1.0, saturate(draw.amount + input.values.x));
    const bool lit = noise < gone + draw.edgeWidth;
    const float3 color = lit ? draw.edgeColor.rgb : texel.rgb;
    const float alpha = noise < gone ? 0.0 : texel.a * (lit ? draw.edgeColor.a : 1.0);
    return float4(color, alpha);
}
