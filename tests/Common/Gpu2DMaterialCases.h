#pragma once

// A game's sprite material: a sprite shader of its own content layer and a `.material.xml` of its values

#include <Common/GpuGameShaderCases.h>

namespace BECore::Tests::Gpu2DMaterial {

    inline constexpr StringView kShader = "GameSprite";

    inline constexpr StringView kDescriptor = R"(<Shader source="GameSprite.slang" vertexEntry="vsMain" fragmentEntry="fsMain">
  <parameters><item name="color" x="1" y="1" z="1" color="true"/></parameters>
</Shader>)";

    // What is drawn, tinted, times the `pattern` over the picture and the material's `color`. `showPictureUv` paints the place in the picture instead.
    // Of the per-sprite values, x flashes towards white and y shifts what is sampled to the right
    inline constexpr StringView kSource = R"(#include "Sprite2D.slangh"

struct DrawConstants {
    float4 color;
    float showPictureUv;
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(1) Sampler2D pattern;

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    const float2 place = SpritePictureUv(input);
    const float4 texel = SampleSpriteInside(input, input.uv + float2(input.values.y, 0.0));
    const float4 plain = texel * input.color * pattern.Sample(place) * draw.color;
    const float3 flashed = lerp(plain.rgb, float3(1.0), saturate(input.values.x));
    return float4(draw.showPictureUv != 0.0 ? float3(place, 0.0) : flashed, plain.a);
}
)";

    inline constexpr StringView kMaterial = R"(<Material shader="GameSprite">
  <parameters><item name="color" x="1" y="0.5" z="0.25"/></parameters>
</Material>)";

}  // namespace BECore::Tests::Gpu2DMaterial
