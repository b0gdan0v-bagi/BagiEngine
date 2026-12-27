// The billboards of the lit pass (the ShaderId "Particle3D", Renderer3D): a unit quad per instance, laid out along the camera's right and up so
// that it faces the camera, a texel times the instance's colour. The scene's light (for a draw that takes it) and its fog are computed at the
// centre of the quad, in the vertex stage, so a quad is shaded as one and the fragment stage reads no block.

#include "ShaderBindings.slangh"
#include "Srgb.slangh"
#include "Environment.slangh"
#include "Finite.slangh"
#include "LocalLights.slangh"

// How far past the side of a billboard the sun still reaches: a puff of smoke is no surface with a dark back
static const float kSunWrap = 0.5;

// LitFrameConstants of Renderer3DConstants.h up to the cascades, field by field
struct FrameConstants {
    float4x4 viewProjection;
    float4 lightDirection;  // unit, world space, pointing TO the light
    float4 lightColor;      // linear
    float4 ambientColor;    // linear
    float4x4 lightViewProjection;  // the shadow's two, not read
    float4 shadowParams;
    LocalLightData localLights[kMaxLocalLights];
    float4 cameraPosition;  // xyz: world space
    float4 irradiance[9];   // xyz: the environment's spherical-harmonic coefficients
    float4 environment;     // x: intensity, 0 for no environment; z, w: cosine and sine of the yaw
    float4 fogColor;        // rgb: linear; w: the density, 0 for no fog
    float4 fogParams;       // x: the height falloff, y: the base height, z: the start distance
};

// BillboardDrawConstants of Renderer3DConstants.h
struct DrawConstants {
    float4 cameraRight;
    float4 cameraUp;
    float4 lighting;   // x: 1 for a lit draw; y: how many local lights the picture has
    float4 fogShares;  // x: the fog dims the colour, y: the alpha, z: its colour comes in
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D image;

// The corner of the quad, then BillboardInstance field by field
struct VertexInput {
    [[vk::location(0)]] float2 corner : POSITION;     // -0.5 to 0.5, x to the right, y down the screen
    [[vk::location(1)]] float4 placement : TEXCOORD1;  // the centre, and the rotation in degrees, clockwise on the screen
    [[vk::location(2)]] float4 uvRect : TEXCOORD2;
    [[vk::location(3)]] float2 size : TEXCOORD3;
    [[vk::location(4)]] float4 color : COLOR0;  // an sRGB value, straight alpha
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
    [[vk::location(2)]] float3 fog : TEXCOORD1;  // added to the texel times the colour
};

// The light a billboard at `centre` gets: the sky, the sun around a normal toward the camera, and the picture's local lights from any side
float3 BillboardLight(float3 centre) {
    const float3 normal = normalize(frame.cameraPosition.xyz - centre);
    float3 light = frame.ambientColor.rgb;
    if (frame.environment.x > 0.0) {
        // The sky turns by the yaw: the directions it is asked for turn the other way
        light = EnvironmentIrradiance(frame.irradiance, RotateAboutY(normal, frame.environment.z, -frame.environment.w)) * frame.environment.x;
    }
    light += frame.lightColor.rgb * saturate((dot(normal, frame.lightDirection.xyz) + kSunWrap) / (1.0 + kSunWrap));
    for (uint slot = 0; slot < uint(draw.lighting.y); ++slot) {
        float3 toLight;
        light += LocalLightRadiance(frame.localLights[slot], centre, toLight);
    }
    return light;
}

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    const float angle = radians(input.placement.w);
    const float2 local = input.corner * input.size;
    const float2 turned = float2(local.x * cos(angle) - local.y * sin(angle), local.x * sin(angle) + local.y * cos(angle));
    const float3 centre = input.placement.xyz;
    const float3 world = centre + draw.cameraRight.xyz * turned.x - draw.cameraUp.xyz * turned.y;
    VertexOutput output;
    output.position = mul(frame.viewProjection, float4(world, 1.0));
    // The target encodes on write, so the colour is made linear here; alpha is coverage and stays
    float4 color = float4(SrgbToLinear(input.color.rgb), input.color.a);
    if (draw.lighting.x > 0.0) {
        color.rgb *= BillboardLight(centre);
    }
    output.fog = float3(0.0, 0.0, 0.0);
    if (frame.fogColor.w > 0.0) {
        const float opticalDepth = FogOpticalDepth(frame.fogColor.w, frame.fogParams.x, frame.fogParams.y, frame.cameraPosition.y, centre.y, length(centre - frame.cameraPosition.xyz), frame.fogParams.z);
        const float through = exp(-opticalDepth);
        color.rgb *= lerp(1.0, through, draw.fogShares.x);
        color.a *= lerp(1.0, through, draw.fogShares.y);
        output.fog = frame.fogColor.rgb * ((1.0 - through) * draw.fogShares.z);
    }
    output.color = color;
    output.uv = input.uvRect.xy + (input.corner + 0.5) * input.uvRect.zw;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    // The sampler of an sRGB texture decodes the texel
    float4 color = image.Sample(input.uv) * input.color;
    color.rgb = HoldHdr(color.rgb + input.fog);
    return color;
}
