#pragma once

#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Sha256.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/CookTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The engine's own shaders: the descriptors, sources and includes of `config/shaders`
    inline Path EngineShaderFolder() {
        return Path(BagiContentRoots::kEngine) / "config/shaders";
    }

    /// The names of the descriptors in `config/shaders`, sorted; a folder that does not read fails the test
    inline Vector<String> ShippedShaderNames() {
        Vector<String> names;
        const auto walked = WalkDirectory(EngineShaderFolder(), WalkMode::Folder, [&](StringView file, FileKind kind) {
            if (kind == FileKind::File && file.ends_with(".shader")) {
                names.emplace_back(PathStem(file));
            }
            return true;
        });
        EXPECT_TRUE(walked.has_value());
        std::sort(names.begin(), names.end());
        return names;
    }

    /**
     * @brief The shader cache of the tests that compile the shipped shaders: a folder of the default one named by the sources of the compile code
     *
     * The key of a cache entry leaves out the tools' arguments and the rewrites of their output, so in the default folder a changed one would
     * be judged on the blobs of the old code. Empty where the default folder is.
     */
    inline Path TestShaderCacheFolder() {
        const Path base = ShaderCache::DefaultFolder();
        if (base.Empty()) {
            return base;
        }
        const Path sources = Path(BagiContentRoots::kEngine) / "src/Modules/BECore/Renderer/Shader";
        Vector<String> names;
        const auto walked = WalkDirectory(sources, WalkMode::Tree, [&](StringView file, FileKind kind) {
            if (kind == FileKind::File) {
                names.emplace_back(file);
            }
            return true;
        });
        EXPECT_TRUE(walked.has_value() && !names.empty()) << sources.CStr();
        std::sort(names.begin(), names.end());

        Sha256Hasher hasher;
        const auto add = [&](StringView text) {
            const String sized = Format("{}:", text.size());
            hasher.Update({reinterpret_cast<const uint8_t*>(sized.data()), sized.size()});
            hasher.Update({reinterpret_cast<const uint8_t*>(text.data()), text.size()});
        };
        for (const String& name : names) {
            add(name);
            add(ReadFile(sources / name.c_str()));
        }
        constexpr size_t kKeyDigits = 16;
        return base / Format("tests-{}", Sha256Hex(hasher.Finish()).substr(0, kKeyDigits));
    }

    /// The shipped descriptor of the engine's shader @p name (`Lit3DSkinned`), read as the library reads it; a file that does not read fails the test
    inline ShaderDescriptor ShippedDescriptor(StringView name) {
        const auto descriptor = ReadShaderDescriptor(ReadFile(EngineShaderFolder() / Format("{}.shader", name)).c_str());
        EXPECT_TRUE(descriptor.has_value()) << String(name).c_str();
        return descriptor ? *descriptor : ShaderDescriptor{};
    }

    /// slangc and spirv-cross of this machine, looked up once; empty without slangc. A test that needs them skips itself, as the GPU tests do
    inline const Optional<ShaderToolPaths>& TestShaderTools() {
        static const Optional<ShaderToolPaths> tools = FindShaderToolPaths();
        return tools;
    }

#define BAGI_SKIP_WITHOUT_SHADER_TOOLS()                                                                                                                                                               \
    if (!::BECore::Tests::TestShaderTools() || ::BECore::Tests::TestShaderTools()->spirvCross.empty()) {                                                                                               \
        GTEST_SKIP() << "slangc or spirv-cross is not installed";                                                                                                                                      \
    }                                                                                                                                                                                                  \
    static_assert(true)

    /// A request for the source of @p descriptor in the engine's shader folder, compiled in @p workFolder
    inline ShaderCompileRequest MakeEngineShaderRequest(ShaderDescriptor descriptor, const String& workFolder) {
        ShaderCompileRequest request;
        request.sourcePath = String((EngineShaderFolder() / descriptor.source).View());
        request.includeFolders.emplace_back(EngineShaderFolder().View());
        request.tools = *TestShaderTools();
        request.workFolder = workFolder;
        request.descriptor = std::move(descriptor);
        return request;
    }

    inline ShaderDescriptor MakeDescriptor(StringView source, StringView vertexEntry, StringView fragmentEntry, Vector<String> defines = {}, Vector<String> webGlDefines = {}) {
        ShaderDescriptor descriptor;
        descriptor.source = String(source);
        descriptor.vertexEntry = String(vertexEntry);
        descriptor.fragmentEntry = String(fragmentEntry);
        descriptor.defines = std::move(defines);
        descriptor.webGlDefines = std::move(webGlDefines);
        return descriptor;
    }

    /// A shader of the tests' own, so a content test depends on no engine shader: a frame block and one vertex input (the second form adds a second one)
    inline constexpr StringView kTinyDescriptor = R"(<Shader source="Tiny.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)";

    inline String TinySource(bool withUv) {
        return Format(R"(#include "ShaderBindings.slangh"

struct FrameConstants {{ float4x4 projection; }};
BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;

struct VertexInput {{
    [[vk::location(0)]] float2 position : POSITION;
{}
}};
struct VertexOutput {{
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
}};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {{
    VertexOutput output;
    output.position = mul(frame.projection, float4(input.position, 0.0, 1.0));
    output.color = float4(1.0, 1.0, 1.0, 1.0);
    return output;
}}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {{
    return input.color;
}}
)",
                      withUv ? "    [[vk::location(1)]] float2 uv : TEXCOORD0;" : "");
    }

    /// A shader with a draw block and two textures; `half` keeps a float out of the parameters, and 40 bytes of fields make a block to be rounded up
    inline String SurfaceSource() {
        return String(R"(#include "ShaderBindings.slangh"

struct DrawConstants {
    float4 tint;
    float2 scale;
    float gloss;
    int layers;
    half sharpness;
};
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D baseColor;
BAGI_TEXTURE(1) Sampler2D detail;

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain([[vk::location(0)]] float2 position : POSITION) {
    VertexOutput output;
    output.position = float4(position * draw.scale, 0.0, 1.0);
    output.uv = position;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return draw.tint * baseColor.Sample(input.uv) * detail.Sample(input.uv) * (draw.gloss + draw.layers + draw.sharpness);
}
)");
    }

    /// A compiled shader made in code, which needs no tool and writes to a `.shaderbin` that reads back
    inline CompiledShader MakeCooked(StringView name, uint32_t frameConstantsSize) {
        CompiledShader shader;
        shader.name = String(name);
        shader.reflection.frameConstantsSize = frameConstantsSize;
        shader.reflection.vertexLocations = {0};
        shader.reflection.fragmentStage = true;
        shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {1, 2, 3, 4});
        shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Fragment, {5, 6});
        return shader;
    }

    /// MakeCooked() with both stages in every form, which VerifyCooked asks of the `.shaderbin` of a descriptor with a fragment stage
    inline CompiledShader MakeCookedInEveryForm(StringView name, uint32_t frameConstantsSize) {
        CompiledShader shader = MakeCooked(name, frameConstantsSize);
        for (const ShaderForm form : kAllShaderForms) {
            shader.blobs.Set(form, ShaderStage::Vertex, {1});
            shader.blobs.Set(form, ShaderStage::Fragment, {2});
        }
        return shader;
    }

    /// MakeCooked() of a sprite shader as its reflection would say it, with the parameter `color` and the textures `sprite` and `pattern`
    inline CompiledShader MakeCookedSprite(StringView name, uint32_t drawConstantsSize) {
        CompiledShader shader = MakeCooked(name, static_cast<uint32_t>(sizeof(Draw2DConstants)));
        shader.reflection.drawConstantsSize = drawConstantsSize;
        shader.reflection.vertexLocations = {kDraw2DPositionLocation, kDraw2DColorLocation, kDraw2DUvLocation, kSprite2DBoundsLocation, kSprite2DValuesLocation};
        shader.reflection.textureSlots = 2;
        shader.reflection.textureNames = {"sprite", "pattern"};
        shader.reflection.parameters = {{.name = "color", .offset = 0, .components = 4, .defaultValue = {1.0f, 1.0f, 1.0f, 1.0f}, .color = true}};
        return shader;
    }

    /// The environment of a compile of the Vulkan form alone, with a work folder inside @p tree; the test is skipped without the tools
    inline ShaderCompileEnvironment MakeEnvironment(const CookTestTree& tree) {
        ShaderCompileEnvironment environment;
        environment.tools = *TestShaderTools();
        environment.workFolder = String((tree.Root() / "work").View());
        environment.forms = {ShaderForm::VulkanSpirv};
        MakeDirectory(tree.Root() / "work");
        return environment;
    }

    /// The binding macros of the engine's shaders as an include of the layer: what a content shader includes from a lower layer
    inline void WriteTinyBindings(const CookTestTree& tree, size_t layer) {
        tree.Write(layer, "shaders/ShaderBindings.slangh", ReadFile(EngineShaderFolder() / "ShaderBindings.slangh").c_str());
    }

}  // namespace BECore::Tests
