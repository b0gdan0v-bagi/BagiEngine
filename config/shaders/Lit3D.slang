// The lit pipeline of Renderer3D (the ShaderId "Lit3D"), and with SHADOWED defined the one that reads a shadow map ("Lit3DShadowed"): one
// source for every GPU backend. With INSTANCED ("Lit3DInstanced", "Lit3DShadowedInstanced") what the Draw block holds comes per instance,
// as InstanceData, and there is no Draw block. With SURFACE besides INSTANCED ("Lit3DSurfaceInstanced", "Lit3DSurfaceShadowedInstanced") the
// surface has a normal map and the maps of the metallic-roughness model (metallic-roughness, occlusion, emissive), may be cut out by its
// alpha, has two sides and may let the sun through: params and emissive of InstanceData say how. With SKINNED besides both
// ("Lit3DSkinned", with SHADOWED too "Lit3DSkinnedShadowed") the vertices are SkinnedVertex3D and follow the joint matrices of a storage buffer.
// With INSTANCED the point and spot lights of each instance are added to the light (LocalLights.slangh), and the surface is shaded with the
// metallic-roughness model of Pbr.slangh, whose factors come per instance, and the ambient is the environment of Environment.slangh when the
// frame has one (else the flat ambient colour), both dimmed by the frame's ambient occlusion where it has one, and the fog of the frame is
// applied last; without INSTANCED the light is Lambert's alone.
// With INSTANCED and without SKINNED the wind of the frame bends the instances that carry a bend (Wind.slangh). With FADE besides SURFACE and
// INSTANCED ("Lit3DSurfaceFadeInstanced", "Lit3DSurfaceShadowedFadeInstanced") each copy of a fading instance set keeps a share of its pixels
// by its distance from the camera (LodFade.slangh), which the Draw block says; an instance with a fade of its own (a negative pbr.w) keeps the
// share that says. With SKINNED too ("Lit3DSkinnedFade", "Lit3DSkinnedShadowedFade") only the latter are drawn and there is no Draw block.
// With TERRAIN besides INSTANCED (the material family "Terrain": "Terrain", "TerrainShadowed") the surface is four tiled layers mixed by a
// weight map, their tints, repeats and roughness in the Draw block, and it is lit as every instanced surface.

#include "ShaderBindings.slangh"
#ifdef TERRAIN
#include "Srgb.slangh"
#endif
#if defined(SHADOWED) || defined(INSTANCED)
#include "Shadows.slangh"
#endif
#ifdef INSTANCED
#include "Pbr.slangh"
#include "Environment.slangh"
#include "LocalLights.slangh"
#ifndef SKINNED
#include "Wind.slangh"
#endif
#endif
#ifdef FADE
#include "LodFade.slangh"
#endif

// FrameConstants and DrawConstants of Renderer3DConstants.h, field by field: the bytes arrive as they are
struct FrameConstants {
    float4x4 viewProjection;
    float4 lightDirection;  // unit, world space, pointing TO the light
    float4 lightColor;      // linear
    float4 ambientColor;    // linear
};

#ifndef INSTANCED
struct DrawConstants {
    float4x4 model;
    float4 tint;  // linear rgb and alpha
};
#endif

// The Frame block: FrameConstants, with SHADOWED the rest of ShadowedFrameConstants behind it, with INSTANCED the whole LitFrameConstants, the
// camera, the environment, the fog, the shadow's cascades, the wind and the ambient occlusion last
struct FrameBlock {
    FrameConstants lit;
#if defined(SHADOWED) || defined(INSTANCED)
    float4x4 lightViewProjection;
    float4 shadowParams;  // x: one texel of the map in UV, y: the depth bias in map depth units, z: the number of cascades
#endif
#ifdef INSTANCED
    LocalLightData localLights[kMaxLocalLights];
    float4 cameraPosition;  // xyz: world space
    float4 irradiance[9];   // xyz: the environment's spherical-harmonic coefficients
    float4 environment;     // x: intensity, 0 for no environment; y: the top level of the specular texture; z, w: cosine and sine of the yaw
    float4 fogColor;        // rgb: linear; w: the density, 0 for no fog
    float4 fogParams;       // x: the height falloff, y: the base height, z: the start distance
    float4 cascades[kMaxShadowCascades];  // x: the scale, yz: the offset, w: the bias of each
    float4 wind;                          // xy: the direction in the XZ plane, z: the strength, w: the gusts
    float4 windPhase;                     // x: the turn of the gusts, y: that of the sway, z: gusts to a metre
    float4 ambientOcclusion;              // xy: one texel of the picture in UV, z: 1 with an ambient occlusion, else 0
#endif
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameBlock> frame;
#ifndef INSTANCED
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
#endif
#if defined(FADE) && !defined(SKINNED)
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> lodFade;
#endif
#ifdef SKINNED
#include "Skinning.slangh"
#endif
#ifdef TERRAIN
// The parameters of a material of the family: one of each four per layer
struct DrawConstants {
    float4 repeats;  // how many times each layer repeats over the tile
    float4 tint0;    // linear
    float4 tint1;
    float4 tint2;
    float4 tint3;
    float4 roughness;
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D weightMap;  // red, green and blue: the weights of layers 1 to 3
BAGI_TEXTURE(1) Sampler2D layer0;
BAGI_TEXTURE(2) Sampler2D layer1;
BAGI_TEXTURE(3) Sampler2D layer2;
BAGI_TEXTURE(4) Sampler2D layer3;
#ifdef SHADOWED
BAGI_TEXTURE(5) Sampler2D shadowMap;  // the stored depth in r, unfiltered
BAGI_TEXTURE(6) Sampler2D environmentMap;
BAGI_SCREEN_TEXTURE(7) Sampler2D ambientOcclusionMap;
#else
BAGI_TEXTURE(5) Sampler2D environmentMap;
BAGI_SCREEN_TEXTURE(6) Sampler2D ambientOcclusionMap;
#endif
#else
BAGI_TEXTURE(0) Sampler2D baseColor;
#ifdef SHADOWED
BAGI_TEXTURE(1) Sampler2D shadowMap;  // the stored depth in r, unfiltered
#endif
#ifdef SURFACE
// Behind the others: Metal numbers the textures in declaration order, which must be the order of the slots. Every map has its slot and a
// white texture stands in for a missing one.
#ifdef SHADOWED
BAGI_TEXTURE(2) Sampler2D normalMap;
BAGI_TEXTURE(3) Sampler2D metallicRoughnessMap;  // a data texture: green roughness, blue metallic
BAGI_TEXTURE(4) Sampler2D occlusionMap;          // a data texture: red
BAGI_TEXTURE(5) Sampler2D emissiveMap;           // a colour texture, decoded to linear by the sampler
#else
BAGI_TEXTURE(1) Sampler2D normalMap;
BAGI_TEXTURE(2) Sampler2D metallicRoughnessMap;
BAGI_TEXTURE(3) Sampler2D occlusionMap;
BAGI_TEXTURE(4) Sampler2D emissiveMap;
#endif
#endif
#ifdef INSTANCED
// The last numbered texture of every instanced lit shader: the environment's prefiltered radiance, read by level (SampleLevel) and never by an
// automatic one. A white texture stands in without an environment, which the shader then does not read.
#ifdef SURFACE
#ifdef SHADOWED
BAGI_TEXTURE(6) Sampler2D environmentMap;
#else
BAGI_TEXTURE(5) Sampler2D environmentMap;
#endif
#elif defined(SHADOWED)
BAGI_TEXTURE(2) Sampler2D environmentMap;
#else
BAGI_TEXTURE(1) Sampler2D environmentMap;
#endif
// Behind it the screen texture (with TERRAIN above): the ambient occlusion at the picture's size, the share of the ambient light in r. A white
// texture stands in without one.
#ifdef SURFACE
#ifdef SHADOWED
BAGI_SCREEN_TEXTURE(7) Sampler2D ambientOcclusionMap;
#else
BAGI_SCREEN_TEXTURE(6) Sampler2D ambientOcclusionMap;
#endif
#elif defined(SHADOWED)
BAGI_SCREEN_TEXTURE(3) Sampler2D ambientOcclusionMap;
#else
BAGI_SCREEN_TEXTURE(2) Sampler2D ambientOcclusionMap;
#endif
#endif
#endif

// The locations of Vertex3D (Vertex3D.h), with INSTANCED those of InstanceData (Renderer3DConstants.h) behind them
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
#ifdef INSTANCED
    // The columns of the model matrix: a matrix constructor would take them for rows
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
    [[vk::location(7)]] float4 tint : TEXCOORD5;    // linear rgb and alpha
    [[vk::location(8)]] float4 uvRect : TEXCOORD6;  // xy: where the part of the texture starts, zw: its size
    // x: the first joint matrix, y: the scale of the normal map, z: the alpha cutoff, 0 for none, w: how many local lights
    [[vk::location(9)]] float4 params : TEXCOORD7;
#endif
#ifdef SKINNED
    [[vk::location(10)]] uint4 joints : BLENDINDICES;
    [[vk::location(11)]] float4 weights : BLENDWEIGHT;
#endif
#ifdef INSTANCED
    // The indices of its local lights, two to a float; of an instance that bends, its root and in w its turn of the sway
    [[vk::location(12)]] float4 lights : TEXCOORD8;
    [[vk::location(13)]] float4 pbr : TEXCOORD9;  // x: metallic, y: roughness, z: the occlusion strength, w: the bend, 0 for a rigid one
    [[vk::location(14)]] float4 emissive : TEXCOORD10;  // xyz: linear; w: the translucency
#endif
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 normal : NORMAL;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
#ifdef SHADOWED
    [[vk::location(2)]] float4 lightPosition : TEXCOORD1;  // in the clip space of the light
#endif
#ifdef INSTANCED
    [[vk::location(3)]] nointerpolation float4 tint : TEXCOORD2;
    [[vk::location(4)]] float3 world : TEXCOORD3;
    [[vk::location(5)]] nointerpolation float4 params : TEXCOORD4;
    [[vk::location(6)]] nointerpolation float4 lights : TEXCOORD5;
    [[vk::location(7)]] nointerpolation float4 pbr : TEXCOORD6;
    [[vk::location(8)]] nointerpolation float4 emissive : TEXCOORD7;
#endif
#ifdef FADE
    [[vk::location(9)]] nointerpolation float2 fade : TEXCOORD8;  // x: the share switched in, y: the share gone
#endif
};

#ifdef SKINNED
// Moves a vertex and its normal from the mesh at rest to the model in the pose
void Skin(VertexInput input, inout float3 position, inout float3 normal) {
    float4 columns[4];
    BlendJoints(uint(input.params.x), input.joints, input.weights, columns);
    position = (columns[0] * position.x + columns[1] * position.y + columns[2] * position.z + columns[3]).xyz;
    normal = (columns[0] * normal.x + columns[1] * normal.y + columns[2] * normal.z).xyz;
}
#endif

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    float3 position = input.position;
    float3 normal = input.normal;
#ifdef SKINNED
    Skin(input, position, normal);
#endif
#ifdef INSTANCED
    float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
#ifndef SKINNED
    // The normal is not turned with the point
    if (input.pbr.w > 0.0) {
        world.xz += WindOffset(frame.wind, frame.windPhase, input.lights, input.pbr.w, world.y);
    }
#endif
#else
    const float4 world = mul(draw.model, float4(position, 1.0));
#endif
    output.position = mul(frame.lit.viewProjection, world);
#ifdef SHADOWED
    output.lightPosition = mul(frame.lightViewProjection, world);
#endif
    // The model matrix, not its inverse transpose: a non-uniform scale tilts the normal
#ifdef INSTANCED
    output.normal = (input.model0 * normal.x + input.model1 * normal.y + input.model2 * normal.z).xyz;
#ifdef TERRAIN
    output.uv = input.uv;  // over the whole tile, whatever part of its texture the instance's colour is
#else
    output.uv = input.uvRect.xy + input.uv * input.uvRect.zw;
#endif
    output.tint = input.tint;
    output.world = world.xyz;
    output.params = input.params;
    output.lights = input.lights;
    output.pbr = input.pbr;
    output.emissive = input.emissive;
#ifdef FADE
#ifdef SKINNED
    output.fade = InstanceFadeShares(input.pbr.w);
#else
    // A negative bend is the fade of one instance; else a copy of a set, params.x its size and lights its root (InstanceBatches::Fade())
    output.fade = input.pbr.w < 0.0 ? InstanceFadeShares(input.pbr.w) : LodFadeShares(lodFade, input.lights.xyz, input.params.x);
#endif
    // A copy that keeps no pixel fills none: its triangles collapse to a point
    if (output.fade.x <= output.fade.y) {
        output.position = float4(0.0, 0.0, 0.0, 0.0);
    }
#endif
#else
    output.normal = mul(draw.model, float4(normal, 0.0)).xyz;
    output.uv = input.uv;
#endif
    return output;
}

#ifdef SURFACE
// The normal a texel of the normal map gives, in world space. A mesh has no tangents: how the world position and the UV change from pixel to
// pixel says which way u and v grow on the surface. Green points to decreasing v, as in glTF.
float3 MappedNormal(float3 surface, float3 world, float2 uv, float3 texel, float scale) {
    const float3 dp1 = ddx(world);
    const float3 dp2 = ddy(world);
    const float2 duv1 = ddx(uv);
    const float2 duv2 = ddy(uv);
    const float3 dp2perp = cross(dp2, surface);
    const float3 dp1perp = cross(surface, dp1);
    // Without this sign the result would depend on how the screen's axes lie on the surface, which differs by API and by the side seen
    const float handedness = dot(dp1, dp2perp) < 0.0 ? -1.0 : 1.0;
    const float3 tangent = (dp2perp * duv1.x + dp1perp * duv2.x) * handedness;
    const float3 bitangent = (dp2perp * duv1.y + dp1perp * duv2.y) * handedness;
    const float longest = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (!(longest > 0.0)) {
        return surface;  // UVs that do not change over the surface
    }
    const float3 map = texel * 2.0 - 1.0;
    const float2 lean = float2(map.x, -map.y) * (scale * rsqrt(longest));
    return normalize(tangent * lean.x + bitangent * lean.y + surface * map.z);
}
#endif

#ifdef INSTANCED
static const float kOpaqueAlpha = 254.5 / 255.0;  // a filtered sample of an opaque texture may come out a hair below 1

// The share of the ambient light the frame's ambient occlusion lets through at the pixel `at` of the picture. A see-through pixel takes all of
// it: the occlusion there is that of what lies behind
float ScreenOcclusion(float2 at, float alpha) {
    float share = 1.0;
    if (frame.ambientOcclusion.z > 0.0 && alpha >= kOpaqueAlpha) {
        share = ambientOcclusionMap.SampleLevel(at * frame.ambientOcclusion.xy, 0.0).r;
    }
    return share;
}
#endif

#ifdef TERRAIN
// The colour and roughness of the ground at @p uv of the tile: layer 0 takes what the weights of the others leave
float3 MixLayers(float2 uv, out float roughness) {
    // The sampler decodes the map as the colour texture it is loaded as; the weights are the numbers of the file
    const float3 painted = LinearToSrgb(weightMap.Sample(uv).rgb);
    float4 weights = float4(max(0.0, 1.0 - painted.r - painted.g - painted.b), painted);
    weights /= dot(weights, float4(1.0, 1.0, 1.0, 1.0));
    roughness = dot(weights, draw.roughness);
    return layer0.Sample(uv * draw.repeats.x).rgb * draw.tint0.rgb * weights.x + layer1.Sample(uv * draw.repeats.y).rgb * draw.tint1.rgb * weights.y +
           layer2.Sample(uv * draw.repeats.z).rgb * draw.tint2.rgb * weights.z + layer3.Sample(uv * draw.repeats.w).rgb * draw.tint3.rgb * weights.w;
}
#endif

// The texel is already linear (an sRGB texture) and the target encodes on write, so all of this is linear light
[shader("fragment")]
#ifdef SURFACE
float4 fsMain(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target {
#else
float4 fsMain(VertexOutput input) : SV_Target {
#endif
#ifdef TERRAIN
    float groundRoughness;
    const float4 texel = float4(MixLayers(input.uv, groundRoughness), 1.0);
#else
    const float4 texel = baseColor.Sample(input.uv);
#endif
#ifdef INSTANCED
    const float4 tint = input.tint;
#else
    const float4 tint = draw.tint;
#endif
    float3 surface = normalize(input.normal);
    float alpha = texel.a * tint.a;
#ifdef SURFACE
    float3 normal = MappedNormal(surface, input.world, input.uv, normalMap.Sample(input.uv).rgb, input.params.y);
    // With the normal map, before the discard: a sample needs the derivatives of the neighbours
    const float3 metallicRoughnessTexel = metallicRoughnessMap.Sample(input.uv).rgb;
    const float occlusionTexel = occlusionMap.Sample(input.uv).r;
    const float3 emissiveTexel = emissiveMap.Sample(input.uv).rgb;
    // The back of a surface is lit from its own side
    if (!frontFace) {
        surface = -surface;
        normal = -normal;
    }
    // Behind every read that needs derivatives, which a discarded pixel no longer gives its neighbours
    const float cutoff = input.params.z;
    if (cutoff > 0.0) {
        if (alpha < cutoff) {
            discard;
        }
        alpha = 1.0;
    }
#ifdef FADE
    const float noise = LodFadeNoise(input.position.xy);
    if (noise < input.fade.y || noise >= input.fade.x) {
        discard;
    }
#endif
#else
    const float3 normal = surface;
#endif
#ifdef SHADOWED
    // The bias follows the surface as the map holds it, not the normal of the normal map
    const float surfaceLambert = max(0.0, dot(surface, frame.lit.lightDirection.xyz));
#ifdef INSTANCED
    const float shadow = ShadowShare(shadowMap, input.lightPosition, surfaceLambert, frame.shadowParams, frame.cascades);
#else
    const float shadow = ShadowShare(shadowMap, input.lightPosition, surfaceLambert, frame.shadowParams);
#endif
#else
    const float shadow = 1.0;
#endif
#ifdef INSTANCED
#ifdef SURFACE
    const float2 metallicRoughness = PbrMetallicRoughness(input.pbr.x, input.pbr.y, metallicRoughnessTexel);
    // The occlusion dims the ambient light alone, as glTF says: not the sun, the local lights or the emission
    const float materialOcclusion = PbrOcclusion(input.pbr.z, occlusionTexel);
    const float3 emission = PbrEmission(input.emissive.rgb, emissiveTexel);
#else
#ifdef TERRAIN
    const float2 metallicRoughness = float2(input.pbr.x, groundRoughness);
#else
    const float2 metallicRoughness = input.pbr.xy;
#endif
    const float materialOcclusion = 1.0;
    const float3 emission = input.emissive.rgb;
#endif
    const float occlusion = materialOcclusion * ScreenOcclusion(input.position.xy, alpha);
    const PbrSurface pbr = MakePbrSurface(texel.rgb * tint.rgb, metallicRoughness.x, metallicRoughness.y);
    const float3 toViewer = normalize(frame.cameraPosition.xyz - input.world);
    // The shadow is the sun's alone
    const float3 sun = PbrLightResponse(pbr, normal, toViewer, frame.lit.lightDirection.xyz) * (frame.lit.lightColor.rgb * shadow);
    float3 color;
    if (frame.environment.x > 0.0) {
        // The sky turns by the yaw: the directions it is asked for turn the other way
        const float yawCosine = frame.environment.z;
        const float yawSine = -frame.environment.w;
        const float3 reflected = RotateAboutY(ReflectionVector(normal, toViewer), yawCosine, yawSine);
        const float3 irradiance = EnvironmentIrradiance(frame.irradiance, RotateAboutY(normal, yawCosine, yawSine));
        const float3 prefiltered = environmentMap.SampleLevel(EquirectUv(reflected), EnvironmentLod(metallicRoughness.y, frame.environment.y)).rgb;
        color = emission + PbrEnvironmentResponse(pbr, normal, toViewer, irradiance, prefiltered, occlusion) * frame.environment.x + sun;
    } else {
        color = emission + PbrAmbientResponse(pbr, normal, toViewer) * (frame.lit.ambientColor.rgb * occlusion) + sun;
    }
#ifdef SURFACE
    // The sun through a leaf: what reaches the side turned from the viewer
    color += PbrTransmissionResponse(pbr, normal, frame.lit.lightDirection.xyz, input.emissive.w) * (frame.lit.lightColor.rgb * shadow);
#endif
    BAGI_ADD_LOCAL_LIGHTS_PBR(color, frame.localLights, input.lights, input.params.w, input.world, pbr, toViewer, normal);
    if (frame.fogColor.w > 0.0) {
        const float3 fromCamera = input.world - frame.cameraPosition.xyz;
        const float opticalDepth = FogOpticalDepth(frame.fogColor.w, frame.fogParams.x, frame.fogParams.y, frame.cameraPosition.y, input.world.y, length(fromCamera), frame.fogParams.z);
        color = FogApply(color, frame.fogColor.rgb, opticalDepth);
    }
    return float4(color, alpha);
#else
    // LambertTerm() of Renderer3DConstants.h
    const float lambert = max(0.0, dot(normal, frame.lit.lightDirection.xyz));
    const float3 light = frame.lit.ambientColor.rgb + frame.lit.lightColor.rgb * lambert * shadow;
    return float4(texel.rgb * tint.rgb * light, alpha);
#endif
}
