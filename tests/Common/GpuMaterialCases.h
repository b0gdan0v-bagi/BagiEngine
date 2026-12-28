#pragma once

// A game's material: a surface shader of its own content layer and a `.material.xml` of its values, drawn by Renderer3D

#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/GpuGameShaderCases.h>
#include <Common/ScopedContentMount.h>

namespace BECore::Tests::GpuMaterial {

    inline constexpr StringView kShader = "GameFlat";

    inline constexpr StringView kDescriptor = R"(<Shader source="GameFlat.slang" vertexEntry="vsMain" fragmentEntry="fsMain">
  <parameters><item name="color" x="1" y="1" z="1" color="true"/><item name="size" x="1"/></parameters>
</Shader>)";

    // An unlit surface shader: the vertex stage reads `size` of the material block and the fragment stage `color`
    inline constexpr StringView kSource = R"(#include "ShaderBindings.slangh"

struct FrameConstants {
    float4x4 viewProjection;
    float4 lightDirection;
    float4 lightColor;
    float4 ambientColor;
};

struct DrawConstants {
    float4 color;
    float size;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D baseColor;
BAGI_TEXTURE(1) Sampler2D pattern;

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
    [[vk::location(3)]] float4 model0 : TEXCOORD1;
    [[vk::location(4)]] float4 model1 : TEXCOORD2;
    [[vk::location(5)]] float4 model2 : TEXCOORD3;
    [[vk::location(6)]] float4 model3 : TEXCOORD4;
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    const float3 position = input.position * draw.size;
    const float4 world = input.model0 * position.x + input.model1 * position.y + input.model2 * position.z + input.model3;
    VertexOutput output;
    output.position = mul(frame.viewProjection, world);
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return float4(draw.color.rgb * baseColor.Sample(input.uv).rgb * pattern.Sample(input.uv).rgb, draw.color.a);
}
)";

    inline constexpr StringView kMaterial = R"(<Material shader="GameFlat">
  <parameters><item name="color" x="1" y="0.5" z="0.25"/></parameters>
</Material>)";

    /// The colour and the float of the material reach both stages of the shader `GameFlat` of the library, its texture is bound by name, and a
    /// changed value shows
    inline void ExpectAMaterialOfGameFlatToDraw(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const TestTempFolder folder("GpuMaterial");
        const ScopedContentMount mount(folder.Root());
        const String path = folder.Write("flat.material.xml", String(kMaterial));
        ResourceManager& resources = CoreManager::GetResourceManager();
        {
            const IntrusivePtr<MaterialResource> material = resources.Load<MaterialResource>(path.c_str()).GetPtr();
            ASSERT_TRUE(material);
            const Array<uint8_t, 4> yellow{255, 255, 0, 255};
            material->SetTexture("pattern"_intern, backend.CreateTexture(yellow.data(), 1, 1));
            const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
            ASSERT_TRUE(cube);
            Material surface;
            material->Apply(surface);
            Scene3D scene;
            scene.instances.push_back(MeshInstance{cube.Get(), surface, Mat4::Scale({3.0f, 3.0f, 3.0f})});

            Renderer3D renderer3D;
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            const auto draw = [&] {
                return CaptureFrame(backend, GpuPass::kBackground, [&] {
                    const std::expected<void, String> rendered = renderer3D.Render(backend, scene, pass);
                    EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                });
            };
            // Inside the face at its full size, outside it at a quarter
            constexpr uint32_t kSideX = 20;
            constexpr uint32_t kMiddleX = GpuPass::kWidth / 2;
            constexpr uint32_t kMiddleY = GpuPass::kHeight / 2;

            const PixelBuffer first = draw();
            const Color asWritten{255, 128, 0, 255};  // the material's colour times the yellow texture
            ExpectPixel(first, kMiddleX, kMiddleY, asWritten);
            ExpectPixel(first, kSideX, kMiddleY, asWritten);
            ExpectPixel(first, 2, 2, GpuPass::kBackground);

            EXPECT_TRUE(material->SetParameter("color"_intern, {0.25f, 1.0f, 1.0f, 1.0f}));
            EXPECT_TRUE(material->SetParameter("size"_intern, {0.25f}));
            const Color changed{64, 255, 0, 255};
            const PixelBuffer second = draw();
            ExpectPixel(second, kMiddleX, kMiddleY, changed);
            ExpectPixel(second, kSideX, kMiddleY, GpuPass::kBackground);

            // The family has no shadowed member: in a scene with a shadow the shader reads the front of the shadowed frame block
            scene.light.shadow = DirectionalShadow{};
            const PixelBuffer shadowed = draw();
            ExpectPixel(shadowed, kMiddleX, kMiddleY, changed);
        }
        resources.Evict(path.c_str());
    }

    /// The game's way: the shader is a descriptor and a source of a content layer of its own, compiled by the run
    inline void ExpectAGameMaterialToDraw(IRenderer& backend) {
        const GpuGameShader::GameShaderLayer layer(kShader, kDescriptor, kSource);
        ASSERT_TRUE(layer.mounted);
        ExpectAMaterialOfGameFlatToDraw(backend);
    }

}  // namespace BECore::Tests::GpuMaterial
