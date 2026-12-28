// The decals of the lit picture (the ShaderId "Decal3D", DecalPass), and with SHADOWED defined the one that reads the shadow map
// ("Decal3DShadowed"): the back faces of a box per instance, drawn over the opaque surfaces that take decals with no depth attachment. A pixel
// reads the depth the lit pass wrote, finds the point of the surface seen there and, where the point lies in the box, lays the material on it,
// its picture on the box's local XZ plane as a plane mesh has it, seen along the box's -Y. The geometric normal and how the picture's
// coordinates change from pixel to pixel are both taken from the neighbouring depths, the nearer one on each side: the derivatives of the
// rebuilt point would jump at a silhouette and pick the wrong mip level along it.

// The Frame block and the shading of the instanced lit shaders
#define INSTANCED

#include "ShaderBindings.slangh"
#include "Finite.slangh"
#include "SceneDepth.slangh"
#include "LitShading.slangh"

// DecalDrawConstants of Renderer3DConstants.h, field by field. Its two first rows are those of SceneDepthConstants, apart, since a struct in
// this block is not at the same byte in every form
struct DrawConstants {
    float4 projection;  // SceneDepthConstants::projection
    float4 texel;       // SceneDepthConstants::texel
    float4 right;       // xyz: the camera's right; w: how far the lit pass drew to the right of where it would without jitter, in UV
    float4 up;          // xyz: the camera's up; w: the same downwards
    float4 forward;     // xyz: the way the camera looks
    float4 blending;    // x: 1 when the scene's light falls on the decal (the Alpha blend); y: 1 to weigh the colour by the alpha (Multiply)
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D sceneDepth;
BAGI_TEXTURE(1) Sampler2D baseColor;
BAGI_TEXTURE(2) Sampler2D normalMap;
BAGI_TEXTURE(3) Sampler2D metallicRoughnessMap;  // a data texture: green roughness, blue metallic
#ifdef SHADOWED
BAGI_TEXTURE(4) Sampler2D shadowMap;
BAGI_TEXTURE(5) Sampler2D environmentMap;
BAGI_SCREEN_TEXTURE(6) Sampler2D ambientOcclusionMap;
#else
BAGI_TEXTURE(4) Sampler2D environmentMap;
BAGI_SCREEN_TEXTURE(5) Sampler2D ambientOcclusionMap;
#endif

// A corner of the box of side 1, then DecalInstanceData field by field
struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    // The rows of the matrix from the world to the box; w: the translation
    [[vk::location(1)]] float4 toLocal0 : TEXCOORD1;
    [[vk::location(2)]] float4 toLocal1 : TEXCOORD2;
    [[vk::location(3)]] float4 toLocal2 : TEXCOORD3;
    [[vk::location(4)]] float4 tint : TEXCOORD4;     // linear rgb and alpha
    [[vk::location(5)]] float4 uvRect : TEXCOORD5;   // xy: where the part of the texture starts, zw: its size
    [[vk::location(6)]] float4 lights : TEXCOORD6;   // the indices of its local lights, two to a float
    [[vk::location(7)]] float4 surface : TEXCOORD7;  // x: metallic, y: roughness, z: the alpha cutoff, 0 for none, w: the scale of the normal map
    // x: the cosine against the box's +Y at which the decal is gone, y: one over the way from there to its whole, z: the distance from the
    // camera at which it is gone, w: one over the way to there
    [[vk::location(8)]] float4 fade : TEXCOORD8;
    [[vk::location(9)]] float4 extra : TEXCOORD9;  // x: how many local lights
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] nointerpolation float4 toLocal0 : TEXCOORD0;
    [[vk::location(1)]] nointerpolation float4 toLocal1 : TEXCOORD1;
    [[vk::location(2)]] nointerpolation float4 toLocal2 : TEXCOORD2;
    [[vk::location(3)]] nointerpolation float4 tint : TEXCOORD3;
    [[vk::location(4)]] nointerpolation float4 uvRect : TEXCOORD4;
    [[vk::location(5)]] nointerpolation float4 lights : TEXCOORD5;
    [[vk::location(6)]] nointerpolation float4 surface : TEXCOORD6;
    [[vk::location(7)]] nointerpolation float4 fade : TEXCOORD7;
    [[vk::location(8)]] nointerpolation float lightCount : TEXCOORD8;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    // The box in the world from the matrix that leads back: the columns of its inverse are the cross products of its rows over its determinant
    const float3 column0 = cross(input.toLocal1.xyz, input.toLocal2.xyz);
    const float3 column1 = cross(input.toLocal2.xyz, input.toLocal0.xyz);
    const float3 column2 = cross(input.toLocal0.xyz, input.toLocal1.xyz);
    const float determinant = dot(input.toLocal0.xyz, column0);
    float3 corner = input.position;
    // A mirrored box would show its front faces, which the pipeline culls: it takes the corners mirrored, which are the same box
    if (determinant < 0.0) {
        corner.x = -corner.x;
    }
    const float3 offset = corner - float3(input.toLocal0.w, input.toLocal1.w, input.toLocal2.w);
    const float3 world = (column0 * offset.x + column1 * offset.y + column2 * offset.z) / determinant;

    VertexOutput output;
    output.position = mul(frame.lit.viewProjection, float4(world, 1.0));
    // No depth is tested: neither the near plane nor the far one may cut a hole into the box
    output.position.z = 0.5 * output.position.w;
    output.toLocal0 = input.toLocal0;
    output.toLocal1 = input.toLocal1;
    output.toLocal2 = input.toLocal2;
    output.tint = input.tint;
    output.uvRect = input.uvRect;
    output.lights = input.lights;
    output.surface = input.surface;
    output.fade = input.fade;
    output.lightCount = input.extra.x;
    return output;
}

// A direction of view space in the world
float3 ToWorld(float3 view) {
    return draw.right.xyz * view.x + draw.up.xyz * view.y - draw.forward.xyz * view.z;
}

// What a direction of the world is in the box's space
float3 ToBox(VertexOutput input, float3 direction) {
    return float3(dot(input.toLocal0.xyz, direction), dot(input.toLocal1.xyz, direction), dot(input.toLocal2.xyz, direction));
}

// The part of `axis` that lies on the surface of the unit normal `normal`, unit; 0 for an axis along the normal
float3 AlongSurface(float3 axis, float3 normal) {
    const float3 flattened = axis - normal * dot(axis, normal);
    const float lengthSquared = dot(flattened, flattened);
    float3 result = float3(0.0, 0.0, 0.0);
    if (lengthSquared > 0.0) {
        result = flattened / sqrt(lengthSquared);
    }
    return result;
}

// The normal a texel of the normal map gives on the surface of normal `normal`: red leans to the box's +X, where u grows, green to its -Z,
// where v falls. A picture stretched along one axis leans less along it, as on a mesh
float3 LeanedNormal(VertexOutput input, float3 normal, float3 texel) {
    const float2 gradient = abs(input.uvRect.zw) * float2(length(input.toLocal0.xyz), length(input.toLocal2.xyz));
    const float2 weights = gradient / max(max(gradient.x, gradient.y), 1.0e-20);
    const float3 map = texel * 2.0 - 1.0;
    const float2 lean = map.xy * weights * input.surface.w;
    const float3 tangent = AlongSurface(input.toLocal0.xyz, normal);
    const float3 bitangent = -AlongSurface(input.toLocal2.xyz, normal);
    return SafeNormalize(tangent * lean.x + bitangent * lean.y + normal * map.z);
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    SceneDepthConstants camera;
    camera.projection = draw.projection;
    camera.texel = draw.texel;
    const float2 pixelUv = input.position.xy * camera.texel.xy;
    const float depth = StoredDepth(sceneDepth, pixelUv);
    // The lit pass drew jittered: the point of this pixel is where the camera without jitter looks that much before it
    const float3 view = ViewPosition(pixelUv - float2(draw.right.w, draw.up.w), depth, camera);
    const float3 world = frame.cameraPosition.xyz + ToWorld(view);
    const float3 local = ToBox(input, world) + float3(input.toLocal0.w, input.toLocal1.w, input.toLocal2.w);
    if (depth >= 1.0 || any(abs(local) > 0.5)) {
        discard;
    }

    // The steps to the neighbouring pixels, one place for all of them so that the jitter cancels out
    const float3 center = ViewPosition(pixelUv, depth, camera);
    const float3 across = ViewTangent(sceneDepth, pixelUv, float2(camera.texel.x, 0.0), center, camera);
    const float3 upward = ViewTangent(sceneDepth, pixelUv, float2(0.0, -camera.texel.y), center, camera);
    const float3 surface = ToWorld(NormalOfTangents(across, upward));

    const float distanceFade = saturate((input.fade.z - length(view)) * input.fade.w);
    const float angleFade = saturate((dot(surface, normalize(input.toLocal1.xyz)) - input.fade.x) * input.fade.y);

    // As a plane mesh maps it: u along +X, v along +Z, the whole picture over the side of 1
    const float2 uv = input.uvRect.xy + (local.xz + 0.5) * input.uvRect.zw;
    const float2 uvAcross = ToBox(input, ToWorld(across)).xz * input.uvRect.zw;
    const float2 uvDown = -ToBox(input, ToWorld(upward)).xz * input.uvRect.zw;
    const float4 texel = baseColor.SampleGrad(uv, uvAcross, uvDown);
    float alpha = texel.a * input.tint.a;
    const float cutoff = input.surface.z;
    if (cutoff > 0.0) {
        if (alpha < cutoff) {
            discard;
        }
        alpha = 1.0;
    }
    alpha *= distanceFade * angleFade;
    if (alpha <= 0.0) {
        discard;
    }

    float3 color = texel.rgb * input.tint.rgb;
    if (draw.blending.x > 0.0) {
        const float2 metallicRoughness = PbrMetallicRoughness(input.surface.x, input.surface.y, metallicRoughnessMap.SampleGrad(uv, uvAcross, uvDown).rgb);
        LitPoint shaded;
        shaded.surface = MakePbrSurface(color, metallicRoughness.x, metallicRoughness.y);
        shaded.world = world;
        shaded.normal = LeanedNormal(input, surface, normalMap.SampleGrad(uv, uvAcross, uvDown).rgb);
        shaded.emission = float3(0.0, 0.0, 0.0);
        // The occlusion of the surface under the decal, which is opaque
        shaded.occlusion = ScreenOcclusion(ambientOcclusionMap, input.position.xy, 1.0);
#ifdef SHADOWED
        const float surfaceLambert = max(0.0, dot(surface, frame.lit.lightDirection.xyz));
        shaded.shadow = ShadowShare(shadowMap, mul(frame.lightViewProjection, float4(world, 1.0)), surfaceLambert, frame.shadowParams, frame.cascades);
#else
        shaded.shadow = 1.0;
#endif
        shaded.translucency = 0.0;
        shaded.lights = input.lights;
        shaded.lightCount = input.lightCount;
        color = ApplyFrameFog(LitColor(environmentMap, shaded), world);
    } else {
        // Add and Multiply take no light: the surface keeps its shading, and fog fades them toward changing nothing
        alpha *= exp(-FrameFogDepth(world));
        // Multiply leaves the target alone only where the colour is weighted by the alpha too
        if (draw.blending.y > 0.0) {
            color *= alpha;
        }
    }
    return float4(HoldHdr(color), alpha);
}
