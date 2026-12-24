// The depth-only pipeline of a shadow map (the ShaderId "ShadowDepth3D"): the vertex stage alone, the rasterizer writes the depth. With
// INSTANCED ("ShadowDepth3DInstanced") the model comes per instance, from InstanceData, and there is no Draw block. With SKINNED besides
// ("ShadowDepth3DSkinned") the vertices are SkinnedVertex3D and follow the joint matrices of a storage buffer, so a pose casts its own shadow.
// With CUTOUT besides INSTANCED ("ShadowDepth3DCutoutInstanced") a fragment stage drops the pixels the alpha test of the lit surface drops, so
// a cutout casts the shadow of what is seen of it. With WIND besides INSTANCED ("ShadowDepth3DWindInstanced", and the cut-out one) the wind
// bends the casters that carry a bend, as it bends them in the lit pass. With FADE besides CUTOUT, INSTANCED and WIND
// ("ShadowDepth3DFadeInstanced") the copies of a fading instance set keep the share of their pixels they keep in the lit pass, by the borders
// the Draw block of this variant holds (LodFade.slangh).

#include "ShaderBindings.slangh"
#ifdef WIND
#include "Wind.slangh"
#endif
#ifdef FADE
#include "LodFade.slangh"
#endif

// ShadowPassConstants (with WIND ShadowPassWindConstants) and DrawConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct ShadowPassConstants {
    float4x4 lightViewProjection;
#ifdef WIND
    float4 wind;
    float4 windPhase;
#endif
};

#ifndef INSTANCED
struct DrawConstants {
    float4x4 model;
    float4 tint;  // not read here: the block is the one of the lit pipeline
};
#endif

BAGI_FRAME_BLOCK ConstantBuffer<ShadowPassConstants> frame;
#ifndef INSTANCED
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
#endif
#ifdef FADE
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> lodFade;
#endif
#ifdef SKINNED
#include "Skinning.slangh"
#endif
#ifdef CUTOUT
BAGI_TEXTURE(0) Sampler2D baseColor;
#endif

// Of Vertex3D (Vertex3D.h) the position, with INSTANCED of InstanceData (Renderer3DConstants.h) the columns of the model; with CUTOUT what
// Lit3D.slang cuts by besides, with WIND what it bends by
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
#ifdef CUTOUT
    [[vk::location(2)]] float2 uv : TEXCOORD0;
#endif
#ifdef INSTANCED
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
#endif
#ifdef CUTOUT
    [[vk::location(7)]] float4 tint : TEXCOORD5;    // its alpha alone
    [[vk::location(8)]] float4 uvRect : TEXCOORD6;  // xy: where the part of the texture starts, zw: its size
    [[vk::location(9)]] float4 params : TEXCOORD7;  // z: the alpha cutoff
#endif
#ifdef WIND
    [[vk::location(12)]] float4 lights : TEXCOORD8;  // xyz: the root, w: its turn of the sway
    [[vk::location(13)]] float4 pbr : TEXCOORD9;     // w: the bend, 0 for a rigid one
#endif
#ifdef SKINNED
    [[vk::location(9)]] float4 params : TEXCOORD7;  // x: the first joint matrix
    [[vk::location(10)]] uint4 joints : BLENDINDICES;
    [[vk::location(11)]] float4 weights : BLENDWEIGHT;
#endif
};

#ifdef CUTOUT
struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] nointerpolation float2 alpha : TEXCOORD1;  // x: the tint's, y: the cutoff
#ifdef FADE
    [[vk::location(2)]] nointerpolation float2 fade : TEXCOORD2;  // LodFadeShares()
#endif
};
#endif

[shader("vertex")]
#ifdef CUTOUT
VertexOutput vsMain(VertexInput input) {
#else
float4 vsMain(VertexInput input) : SV_Position {
#endif
    float3 position = input.position;
#ifdef SKINNED
    float4 columns[4];
    BlendJoints(uint(input.params.x), input.joints, input.weights, columns);
    position = (columns[0] * position.x + columns[1] * position.y + columns[2] * position.z + columns[3]).xyz;
#endif
#ifdef INSTANCED
    float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
#ifdef WIND
    if (input.pbr.w > 0.0) {
        world.xz += WindOffset(frame.wind, frame.windPhase, input.lights, input.pbr.w, world.y);
    }
#endif
#else
    const float4 world = mul(draw.model, float4(position, 1.0));
#endif
#ifdef CUTOUT
    VertexOutput output;
    output.position = mul(frame.lightViewProjection, world);
    output.uv = input.uvRect.xy + input.uv * input.uvRect.zw;
    output.alpha = float2(input.tint.a, input.params.z);
#ifdef FADE
    // The camera's place, not the light's: the shadow is that of what the picture shows
    output.fade = LodFadeShares(lodFade, input.lights.xyz, input.params.x);
    if (output.fade.x <= output.fade.y) {
        output.position = float4(0.0, 0.0, 0.0, 0.0);
    }
#endif
    return output;
#else
    return mul(frame.lightViewProjection, world);
#endif
}
#ifdef CUTOUT

[shader("fragment")]
void fsMain(VertexOutput input) {
    if (baseColor.Sample(input.uv).a * input.alpha.x < input.alpha.y) {
        discard;
    }
#ifdef FADE
    const float noise = LodFadeNoise(input.position.xy);
    if (noise < input.fade.y || noise >= input.fade.x) {
        discard;
    }
#endif
}
#endif
