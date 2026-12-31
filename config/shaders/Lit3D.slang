// The lit shader of Renderer3D, one source for every variant and every GPU backend; the `.shader` files name the variants by their defines.
// Every variant is compiled with INSTANCED: what one instance owns comes as InstanceData, and there is no Draw block of its own. SHADOWED reads
// a shadow map. With SURFACE besides INSTANCED the surface has a normal map and the maps of the metallic-roughness model (metallic-roughness, occlusion, emissive),
// may be cut out by its alpha, has two sides and may let the sun through: params and emissive of InstanceData say how. With SKINNED besides both
// the vertices are SkinnedVertex3D and follow the joint matrices of a storage buffer.
// With INSTANCED the point and spot lights of each instance are added to the light (LocalLights.slangh), and the surface is shaded with the
// metallic-roughness model of Pbr.slangh, whose factors come per instance, and the ambient is the environment of Environment.slangh when the
// frame has one (else the flat ambient colour), both dimmed by the frame's ambient occlusion where it has one, and the fog of the frame is
// applied last.
// With INSTANCED and without SKINNED the wind of the frame bends the instances that carry a bend (Wind.slangh). With FADE besides SURFACE and
// INSTANCED each copy of a fading instance set keeps a share of its pixels by its distance from the camera (LodFade.slangh), which the Draw
// block says; an instance with a fade of its own (a negative pbr.w) keeps the share that says. With SKINNED too only the latter are drawn and
// there is no Draw block.
// With TERRAIN besides INSTANCED the surface is four tiled layers mixed by a weight map, their tints, repeats, roughness and the hiding of the
// repeat (TerrainDetile.slangh) in the Draw block, and it is lit as every instanced surface.
// With REFLECT besides SURFACE and INSTANCED (ScreenReflectionPass) the surface is drawn again over the finished lit picture, and its fragment
// stage adds what its reflected ray finds on the screen in the place of the environment (ScreenReflection.slangh); the vertex stage is that of
// the lit pass, so the depths agree.

#include "ShaderBindings.slangh"
#include "Finite.slangh"
#ifdef TERRAIN
#include "Srgb.slangh"
#include "TerrainDetile.slangh"
#endif
#include "LitShading.slangh"
#ifdef REFLECT
#include "ScreenReflection.slangh"
#endif
#if defined(INSTANCED) && !defined(SKINNED)
#include "Wind.slangh"
#endif
#ifdef FADE
#include "LodFade.slangh"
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
    float4 detile;     // the side of a cell of the detiling lattice in metres, 0: the layer is read as it is
    float4 variation;  // how far the brightness varies over the ground, 0 to 1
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
#ifdef REFLECT
BAGI_TEXTURE(1) Sampler2D normalMap;
BAGI_TEXTURE(2) Sampler2D metallicRoughnessMap;
BAGI_TEXTURE(3) Sampler2D occlusionMap;
BAGI_TEXTURE(4) Sampler2D sceneDepth;        // of the lit pass, the stored depth in r, unfiltered
BAGI_TEXTURE(5) Sampler2D reflectionSource;  // the atlas of ScreenReflectionSource
BAGI_TEXTURE(6) Sampler2D environmentMap;
BAGI_SCREEN_TEXTURE(7) Sampler2D ambientOcclusionMap;
#else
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
#ifdef REFLECT
    [[vk::location(9)]] float viewDepth : TEXCOORD8;
#endif
};

#ifdef SKINNED
// Moves a vertex and its normal from the mesh at rest to the model in the pose
void Skin(VertexInput input, inout float3 position, inout float3 normal) {
    float4 columns[4];
    BlendJoints(uint(input.params.x), input.joints, input.weights, columns);
    position = SkinPosition(columns, position);
    normal = SkinDirection(columns, normal);
}
#endif

#ifndef SKINNED
// kWallFootNormalLength of Vertex3D.h
static const float kWallFootNormalLength = 16.0;

// Makes the normal of a wall's foot unit and returns the way up from it to the vertex above, 0 for any other vertex
float TakeWallDrop(inout float3 normal) {
    const float normalLength = length(normal);
    float drop = 0.0;
    if (normalLength >= kWallFootNormalLength) {
        drop = normalLength - kWallFootNormalLength;
        normal /= normalLength;
    }
    return drop;
}
#endif

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    float3 position = input.position;
    float3 normal = input.normal;
    float wallDrop = 0.0;
#ifdef SKINNED
    Skin(input, position, normal);
#else
    wallDrop = TakeWallDrop(normal);
#endif
#ifdef INSTANCED
    float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
#ifndef SKINNED
    // The normal is not turned with the point
    if (input.pbr.w > 0.0) {
        world.xz += WindOffset(frame.wind, frame.windPhase, input.lights, input.pbr.w, world.y);
    }
#endif
#endif
    output.position = mul(frame.lit.viewProjection, world);
#ifdef SHADOWED
    // A wall takes the shadow of the ground at its top: the lookup from below it would find that ground in the way
    output.lightPosition = mul(frame.lightViewProjection, world + input.model1 * wallDrop);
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
#ifdef REFLECT
    output.viewDepth = output.position.w;
    // An instance that can only be rough fills no pixel: its triangles collapse to a point
    if (reflection.maps.y == 0.0 && input.pbr.y > reflection.limits.x) {
        output.position = float4(0.0, 0.0, 0.0, 0.0);
    }
#endif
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
    // One return: an early one becomes a loop with a `break` in GLSL ES, where ANGLE on Direct3D 11 gives 0 for the derivatives above
    float3 normal = surface;
    // UVs that do not change over the surface keep its own normal
    if (longest > 0.0) {
        const float3 map = texel * 2.0 - 1.0;
        const float2 lean = float2(map.x, -map.y) * (scale * rsqrt(longest));
        normal = SafeNormalize(tangent * lean.x + bitangent * lean.y + surface * map.z);
    }
    return normal;
}
#endif

#ifdef TERRAIN
// The colour and roughness of the ground at @p uv of the tile and @p world of the scene's XZ plane: layer 0 takes what the weights of the
// others leave
float3 MixLayers(float2 uv, float2 world, out float roughness) {
    // Before any branch: WGSL refuses derivatives where the control flow is not uniform
    const float2 dx = ddx(uv);
    const float2 dy = ddy(uv);
    // The sampler decodes the map as the colour texture it is loaded as; the weights are the numbers of the file
    const float3 painted = LinearToSrgb(weightMap.Sample(uv).rgb);
    float4 weights = float4(max(0.0, 1.0 - painted.r - painted.g - painted.b), painted);
    weights /= dot(weights, float4(1.0, 1.0, 1.0, 1.0));
    roughness = dot(weights, draw.roughness);

    float4 shares = weights;
    if (any(draw.variation > 0.0)) {
        shares *= 1.0 + saturate(draw.variation) * GroundNoise(world);
    }
    const float4 repeats = draw.repeats;
    const bool cheap = frame.ambientOcclusion.w > 0.0;
    return SampleGroundLayer(layer0, world, draw.detile.x, cheap, weights.x, uv * repeats.x, dx * repeats.x, dy * repeats.x) * draw.tint0.rgb * shares.x +
           SampleGroundLayer(layer1, world, draw.detile.y, cheap, weights.y, uv * repeats.y, dx * repeats.y, dy * repeats.y) * draw.tint1.rgb * shares.y +
           SampleGroundLayer(layer2, world, draw.detile.z, cheap, weights.z, uv * repeats.z, dx * repeats.z, dy * repeats.z) * draw.tint2.rgb * shares.z +
           SampleGroundLayer(layer3, world, draw.detile.w, cheap, weights.w, uv * repeats.w, dx * repeats.w, dy * repeats.w) * draw.tint3.rgb * shares.w;
}
#endif

#ifdef REFLECT
// What the screen adds to a surface: the difference between what its reflected ray hits and the environment the lit pass put there, weighted
// as that was, so a miss adds nothing. It may be below 0, a dark thing against a bright sky; the float target takes it
[shader("fragment")]
float4 fsMain(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target {
    const float4 texel = baseColor.Sample(input.uv);
    float3 surface = SafeNormalize(input.normal);
    // Every read that needs derivatives comes before a discard, which takes them from the neighbours
    const float3 mapped = MappedNormal(surface, input.world, input.uv, normalMap.Sample(input.uv).rgb, input.params.y);
    const float3 metallicRoughnessTexel = metallicRoughnessMap.Sample(input.uv).rgb;
    const float occlusionTexel = occlusionMap.Sample(input.uv).r;
    // The white texture that stands in for a missing normal map is not a flat one
    float3 normal = reflection.maps.x > 0.0 ? mapped : surface;
    if (!frontFace) {
        surface = -surface;
        normal = -normal;
    }
    float alpha = texel.a * input.tint.a;
    const float cutoff = input.params.z;
    if (cutoff > 0.0) {
        if (alpha < cutoff) {
            discard;
        }
        alpha = 1.0;
    }
    // Only the surface the lit pass left in the pixel: the w of a clip position of a perspective camera is the view depth
    const float stored = StoredDepth(sceneDepth, input.position.xy * reflection.image.zw);
    if (!(stored < 1.0) || abs(input.viewDepth - LinearViewDepth(stored, ReflectionCamera())) > input.viewDepth * kReflectionDepthTolerance) {
        discard;
    }
    const float2 metallicRoughness = PbrMetallicRoughness(input.pbr.x, input.pbr.y, metallicRoughnessTexel);
    if (metallicRoughness.y > reflection.limits.x) {
        discard;
    }
    const PbrSurface pbr = MakePbrSurface(texel.rgb * input.tint.rgb, metallicRoughness.x, metallicRoughness.y);
    const float3 toViewer = normalize(frame.cameraPosition.xyz - input.world);
    const float3 direction = ReflectionVector(normal, toViewer);
    const float surfaceConfidence = ReflectionSurfaceConfidence(direction, toViewer, pbr.roughness);
    float3 added = float3(0.0, 0.0, 0.0);
    // A mapped normal may turn the ray into the surface itself, about which the screen has nothing to say
    if (surfaceConfidence > 0.0 && dot(direction, surface) > 0.0) {
        const ReflectionHit hit = TraceReflection(sceneDepth, input.world + surface * (input.viewDepth * kReflectionLift), direction);
        if (hit.confidence > 0.0) {
            const float occlusion = PbrOcclusion(input.pbr.z, occlusionTexel) * ScreenOcclusion(ambientOcclusionMap, input.position.xy, alpha);
            const float3 difference = ReflectedPicture(reflectionSource, hit, pbr.roughness) - AmbientSpecularRadiance(environmentMap, normal, toViewer, pbr.roughness);
            // The lit pass laid the surface over the picture by its alpha and behind the fog
            const float share = occlusion * alpha * exp(-FrameFogDepth(input.world)) * hit.confidence * surfaceConfidence;
            added = PbrAmbientSpecularResponse(pbr, normal, toViewer) * difference * share;
        }
    }
    return float4(HoldHdr(added), 1.0);
}
#else
// The texel is already linear (an sRGB texture) and the target encodes on write, so all of this is linear light
[shader("fragment")]
#ifdef SURFACE
float4 fsMain(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target {
#else
float4 fsMain(VertexOutput input) : SV_Target {
#endif
#ifdef TERRAIN
    float groundRoughness;
    const float4 texel = float4(MixLayers(input.uv, input.world.xz, groundRoughness), 1.0);
#else
    const float4 texel = baseColor.Sample(input.uv);
#endif
#ifdef INSTANCED
    const float4 tint = input.tint;
#endif
    float3 surface = SafeNormalize(input.normal);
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
    LitPoint shaded;
    shaded.surface = MakePbrSurface(texel.rgb * tint.rgb, metallicRoughness.x, metallicRoughness.y);
    shaded.world = input.world;
    shaded.normal = normal;
    shaded.emission = emission;
    shaded.occlusion = materialOcclusion * ScreenOcclusion(ambientOcclusionMap, input.position.xy, alpha);
    shaded.shadow = shadow;
#ifdef SURFACE
    shaded.translucency = input.emissive.w;
#else
    shaded.translucency = 0.0;
#endif
    shaded.lights = input.lights;
    shaded.lightCount = input.params.w;
    const float3 color = ApplyFrameFog(LitColor(environmentMap, shaded), input.world);
    return float4(HoldHdr(color), alpha);
#endif
}
#endif
