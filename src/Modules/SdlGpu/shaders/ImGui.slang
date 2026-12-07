// The shaders of imgui_impl_sdlgpu3 with one change: ImGui's vertex colours are sRGB values and the targets here are sRGB, which encode
// on write, so the vertex stage makes the colour linear (as the Vulkan module's imgui.vert.glsl). The inputs, the block and the sampler are
// those of the upstream shaders, so ImGui_ImplSDLGPU3_RenderDrawData() draws with a pipeline of these

#include "../../BECore/Renderer/Render3D/Shaders/ShaderBindings.slangh"

// What the upstream backend pushes into vertex uniform slot 0
struct ImGuiConstants {
    float2 scale;
    float2 translation;
};

BAGI_FRAME_BLOCK ConstantBuffer<ImGuiConstants> constants;
BAGI_TEXTURE(0) Sampler2D image;

// ImDrawVert
struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
    [[vk::location(2)]] float4 color : COLOR0;  // an sRGB value, straight alpha
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
};

// The exact sRGB transfer function
float3 SrgbToLinear(float3 value) {
    const float3 low = value / 12.92;
    const float3 high = pow((value + 0.055) / 1.055, float3(2.4));
    return select(value <= float3(0.04045), low, high);
}

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    // The scale and the translation give clip space with Y down; SDL's is Y up
    output.position = float4(input.position * constants.scale + constants.translation, 0.0, 1.0);
    output.position.y = -output.position.y;
    output.color = float4(SrgbToLinear(input.color.rgb), input.color.a);
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return input.color * image.Sample(input.uv);
}
