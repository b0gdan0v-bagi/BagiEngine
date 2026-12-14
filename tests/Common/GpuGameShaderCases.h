#pragma once

// A game ships a shader of its own: a content layer over the engine's with a descriptor and a source, drawn with by every GPU backend

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <Common/EngineEnvironment.h>
#include <Common/GpuPassCases.h>
#include <Common/TempPath.h>

namespace BECore::Tests::GpuGameShader {

    inline constexpr StringView kDescriptor = R"(<Shader source="GameSolid.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)";

    // One float2 position at location 0 and a Frame block of one colour: nothing of the engine's own shaders
    inline constexpr StringView kSource = R"(#include "ShaderBindings.slangh"

struct FrameConstants {
    float4 color;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
};

[shader("vertex")]
float4 vsMain(VertexInput input) : SV_Position {
    return float4(input.position, 0.0, 1.0);
}

[shader("fragment")]
float4 fsMain() : SV_Target {
    return frame.color;
}
)";

    /// A game's `config` layer with a shader, `GameSolid` unless named, on top of the engine's on the global file system for as long as the object lives
    class GameShaderLayer {
    public:
        explicit GameShaderLayer(StringView name = "GameSolid", StringView descriptor = kDescriptor, StringView source = kSource) : _folder("GameShaderLayer") {
            EngineEnvironment::EnsureCoreServices();
            _folder.Write(Format("game/config/shaders/{}.shader", name).c_str(), String(descriptor));
            _folder.Write(Format("game/config/shaders/{}.slang", name).c_str(), String(source));
            FileSystem& fs = CoreManager::GetFileSystem();
            _engineLayers = fs.GetMountLayers(MountPoints::config);
            mounted = fs.Mount(MountPoints::config, Path(_folder.PathOf("game/config")));
            EXPECT_TRUE(mounted);
            CoreManager::GetShaderLibrary().Refresh();
        }

        // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
        ~GameShaderLayer() {
            FileSystem& fs = CoreManager::GetFileSystem();
            fs.Unmount(MountPoints::config);
            for (const Path& layer : _engineLayers) {
                EXPECT_TRUE(fs.Mount(MountPoints::config, layer));
            }
            CoreManager::GetShaderLibrary().Refresh();
        }

        /// Writes @p text as the file @p name of the layer's shaders folder
        void WriteShaderFile(StringView name, StringView text) const {
            _folder.Write(Format("game/config/shaders/{}", name).c_str(), String(text));
        }

        GameShaderLayer(const GameShaderLayer&) = delete;
        GameShaderLayer& operator=(const GameShaderLayer&) = delete;

        bool mounted = false;

    private:
        TestTempFolder _folder;
        Vector<Path> _engineLayers;
    };

    /// What a game writes to draw with its shader: the layouts and block sizes of what the shader declares
    inline PipelineDesc MakeGameSolidPipelineDesc(ShaderId shader) {
        PipelineDesc desc;
        desc.shader = shader;
        desc.vertexLayout.stride = 2 * sizeof(float);
        desc.vertexLayout.AddAttribute(0, VertexFormat::Float2, 0);
        desc.frameConstantsSize = sizeof(Vec4);
        desc.debugName = shader;
        return desc;
    }

    /// A triangle round the middle of the output in the colour the game's Frame block says: the shader of a layer the engine was not built with
    inline void ExpectAGameShaderToDraw(IRenderer& backend) {
        const GameShaderLayer layer;
        ASSERT_TRUE(layer.mounted);
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(MakeGameSolidPipelineDesc("GameSolid"_intern));
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        const IntrusivePtr<IGpuPipeline> pipeline = std::move(*made);

        const Color color{200, 60, 40, 255};
        const Vec4 linear = ColorToLinear(color);
        const Array<float, 6> vertices{-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f};
        const Array<uint32_t, 3> indices{0, 1, 2};
        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;
        const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
            device->BeginPass(pass);
            device->SetPipeline(*pipeline);
            device->SetConstants(ConstantsSlot::Frame, BytesOf(linear));
            device->SetFrameGeometry({reinterpret_cast<const std::byte*>(vertices.data()), sizeof(vertices)}, indices);
            device->DrawIndexed(static_cast<uint32_t>(indices.size()), 0, 0);
            device->EndPass();
        });
        ExpectPixel(image, GpuPass::kWidth / 2, GpuPass::kHeight / 2, color);
        ExpectPixel(image, 3, 3, GpuPass::kBackground);
    }

    /// A shader no layer has is a refusal that names it, and the shader of a layer is gone with the layer
    inline void ExpectAMissingShaderToBeRefusedByName(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        {
            const GameShaderLayer layer;
            ASSERT_TRUE(layer.mounted);
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(MakeGameSolidPipelineDesc("NoSuchGameShader"_intern));
            ASSERT_FALSE(made.has_value());
            EXPECT_NE(made.error().find("NoSuchGameShader"), String::npos) << made.error().c_str();
        }
        const std::expected<IntrusivePtr<IGpuPipeline>, String> gone = device->CreatePipeline(MakeGameSolidPipelineDesc("GameSolid"_intern));
        ASSERT_FALSE(gone.has_value());
        EXPECT_NE(gone.error().find("GameSolid"), String::npos) << gone.error().c_str();
    }

}  // namespace BECore::Tests::GpuGameShader
