// The lit pipeline of Renderer3D (the ShaderId "Lit3D"), and with SHADOWED defined the one that reads a shadow map ("Lit3DShadowed"): one
// source for every GPU backend. With INSTANCED ("Lit3DInstanced", "Lit3DShadowedInstanced") what the Draw block holds comes per instance,
// as InstanceData, and there is no Draw block. With SURFACE besides INSTANCED ("Lit3DSurfaceInstanced", "Lit3DSurfaceShadowedInstanced") the
// surface has a normal map and the maps of the metallic-roughness model (metallic-roughness, occlusion, emissive), may be cut out by its
// alpha and has two sides: params of InstanceData says how. With SKINNED besides both
// ("Lit3DSkinned", with SHADOWED too "Lit3DSkinnedShadowed") the vertices are SkinnedVertex3D and follow the joint matrices of a storage buffer.
// With INSTANCED the point and spot lights of each instance are added to the light (LocalLights.slangh), and the surface is shaded with the
// metallic-roughness model of Pbr.slangh, whose factors come per instance, and the ambient is the environment of Environment.slangh when the
// frame has one (else the flat ambient colour) and the fog of the frame is applied last; without INSTANCED the light is Lambert's alone.

#include "ShaderBindings.slangh"
#ifdef INSTANCED
#include "Pbr.slangh"
#include "Environment.slangh"
#include "LocalLights.slangh"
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
// camera, the environment and the fog last
struct FrameBlock {
    FrameConstants lit;
#if defined(SHADOWED) || defined(INSTANCED)
    float4x4 lightViewProjection;
    float4 shadowParams;  // x: one texel of the map in UV, y: the depth bias in map depth units
#endif
#ifdef INSTANCED
    LocalLightData localLights[kMaxLocalLights];
    float4 cameraPosition;  // xyz: world space
    float4 irradiance[9];   // xyz: the environment's spherical-harmonic coefficients
    float4 environment;     // x: intensity, 0 for no environment; y: the top level of the specular texture; z, w: cosine and sine of the yaw
    float4 fogColor;        // rgb: linear; w: the density, 0 for no fog
    float4 fogParams;       // x: the height falloff, y: the base height, z: the start distance
#endif
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameBlock> frame;
#ifndef INSTANCED
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
#endif
#ifdef SKINNED
#include "Skinning.slangh"
#endif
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
// The last texture of every instanced lit shader: the environment's prefiltered radiance, read by level (SampleLevel) and never by an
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
    [[vk::location(12)]] float4 lights : TEXCOORD8;  // the indices of its local lights, two to a float
    [[vk::location(13)]] float4 pbr : TEXCOORD9;       // x: metallic, y: roughness, z: the occlusion strength
    [[vk::location(14)]] float4 emissive : TEXCOORD10;  // xyz: linear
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
    const float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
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
    output.uv = input.uvRect.xy + input.uv * input.uvRect.zw;
    output.tint = input.tint;
    output.world = world.xyz;
    output.params = input.params;
    output.lights = input.lights;
    output.pbr = input.pbr;
    output.emissive = input.emissive;
#else
    output.normal = mul(draw.model, float4(normal, 0.0)).xyz;
    output.uv = input.uv;
#endif
    return output;
}

#ifdef SHADOWED
static const int kShadowFilterRadius = 1;  // texels to each side of the one the point falls in
static const float kMaxShadowSlope = 4.0;  // the bias grows no further on surfaces the light only grazes
static const float kMinLambert = 0.0001;

// The share of the light that reaches a point: of the texels around it, those that hold nothing nearer to the light than the point
float ShadowShare(float4 lightPosition, float lambert) {
    const float3 ndc = lightPosition.xyz / lightPosition.w;
    // ShadowMapUv() of Renderer3DConstants.h
    const float2 uv = float2(0.5 + ndc.x * 0.5, 0.5 - ndc.y * 0.5);
    if (any(uv < 0.0) || any(uv > 1.0) || ndc.z > 1.0) {
        return 1.0;  // the map says nothing about this point
    }
    // The depth under one texel varies with the tangent of the angle between the surface and the light, so the bias does
    const float tangent = sqrt(max(0.0, 1.0 - lambert * lambert)) / max(lambert, kMinLambert);
    const float reference = ndc.z - frame.shadowParams.y * clamp(tangent, 1.0, kMaxShadowSlope);
    float lit = 0.0;
    for (int y = -kShadowFilterRadius; y <= kShadowFilterRadius; ++y) {
        for (int x = -kShadowFilterRadius; x <= kShadowFilterRadius; ++x) {
            // Level 0 by name: the sample sits behind a branch, where there are no derivatives to rely on
            const float stored = shadowMap.SampleLevel(uv + float2(x, y) * frame.shadowParams.x, 0.0).r;
            lit += reference <= stored ? 1.0 : 0.0;
        }
    }
    const int side = 2 * kShadowFilterRadius + 1;
    return lit / float(side * side);
}
#endif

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

// The texel is already linear (an sRGB texture) and the target encodes on write, so all of this is linear light
[shader("fragment")]
#ifdef SURFACE
float4 fsMain(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target {
#else
float4 fsMain(VertexOutput input) : SV_Target {
#endif
    const float4 texel = baseColor.Sample(input.uv);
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
#else
    const float3 normal = surface;
#endif
#ifdef SHADOWED
    // The bias follows the surface as the map holds it, not the normal of the normal map
    const float shadow = ShadowShare(input.lightPosition, max(0.0, dot(surface, frame.lit.lightDirection.xyz)));
#else
    const float shadow = 1.0;
#endif
#ifdef INSTANCED
#ifdef SURFACE
    const float2 metallicRoughness = PbrMetallicRoughness(input.pbr.x, input.pbr.y, metallicRoughnessTexel);
    // The occlusion dims the ambient light alone, as glTF says: not the sun, the local lights or the emission
    const float occlusion = PbrOcclusion(input.pbr.z, occlusionTexel);
    const float3 emission = PbrEmission(input.emissive.rgb, emissiveTexel);
#else
    const float2 metallicRoughness = input.pbr.xy;
    const float occlusion = 1.0;
    const float3 emission = input.emissive.rgb;
#endif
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
