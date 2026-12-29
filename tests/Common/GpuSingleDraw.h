#pragma once

// A lit, a shadowed and a depth-only shader that draw one mesh a call, what differs in the Draw block: the engine ships none, and the GPU
// cases need a pipeline with a Draw block and a vertex layout of Vertex3D alone, so they carry the shader themselves

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Mat4.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuSingleDraw {

    struct ShaderNames {
        PoolString lit = "TestSingleLit3D"_intern;
        PoolString shadowedLit = "TestSingleLit3DShadowed"_intern;
        PoolString shadowDepth = "TestSingleShadowDepth3D"_intern;
    };

    inline const ShaderNames& Shaders() {
        static const ShaderNames names;
        return names;
    }

    /// The Draw block of the three, field by field
    struct SingleDrawConstants {
        Mat4 model;  ///< model to world
        Vec4 tint;   ///< linear rgb and alpha; the depth-only shader does not read it
    };

    // The Frame block is declared before the Draw block, as Metal numbers them in declaration order. GLSL ES finds the Draw block by its type
    // name, DrawConstants
    // An include stands at the start of a literal: check_includes.py takes one at the start of a line for an include of this header
    inline constexpr StringView kSource = R"slang(#include "ShaderBindings.slangh"
#ifdef DEPTH_ONLY

struct ShadowPassConstants {
    float4x4 lightViewProjection;
};

struct DrawConstants {
    float4x4 model;
    float4 tint;  // not read here: the block is the one of the lit pipeline
};

BAGI_FRAME_BLOCK ConstantBuffer<ShadowPassConstants> frame;
BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
};

[shader("vertex")]
float4 vsMain(VertexInput input) : SV_Position {
    float3 position = input.position;
    const float4 world = mul(draw.model, float4(position, 1.0));
    return mul(frame.lightViewProjection, world);
}

#else

)slang"
                                          R"slang(#include "Finite.slangh"
)slang"
                                          R"slang(#include "LitShading.slangh"

struct DrawConstants {
    float4x4 model;
    float4 tint;  // linear rgb and alpha
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(0) Sampler2D baseColor;
#ifdef SHADOWED
BAGI_TEXTURE(1) Sampler2D shadowMap;  // the stored depth in r, unfiltered
#endif

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 normal : NORMAL;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
#ifdef SHADOWED
    [[vk::location(2)]] float4 lightPosition : TEXCOORD1;  // in the clip space of the light
#endif
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    float3 position = input.position;
    float3 normal = input.normal;
    const float4 world = mul(draw.model, float4(position, 1.0));
    output.position = mul(frame.lit.viewProjection, world);
#ifdef SHADOWED
    output.lightPosition = mul(frame.lightViewProjection, world);
#endif
    output.normal = mul(draw.model, float4(normal, 0.0)).xyz;
    output.uv = input.uv;
    return output;
}

// The texel is already linear (an sRGB texture) and the target encodes on write, so all of this is linear light
[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float4 texel = baseColor.Sample(input.uv);
    const float4 tint = draw.tint;
    float3 surface = SafeNormalize(input.normal);
    float alpha = texel.a * tint.a;
    const float3 normal = surface;
#ifdef SHADOWED
    const float surfaceLambert = max(0.0, dot(surface, frame.lit.lightDirection.xyz));
    const float shadow = ShadowShare(shadowMap, input.lightPosition, surfaceLambert, frame.shadowParams);
#else
    const float shadow = 1.0;
#endif
    // LambertTerm() of Renderer3DConstants.h
    const float lambert = max(0.0, dot(normal, frame.lit.lightDirection.xyz));
    const float3 light = frame.lit.ambientColor.rgb + frame.lit.lightColor.rgb * lambert * shadow;
    return float4(HoldHdr(texel.rgb * tint.rgb * light), alpha);
}
#endif
)slang";

    /// The shader @p name of kSource, compiled here with the engine's includes; a compile that fails fails the test and gives no shader
    inline Optional<CompiledShader> Compile(PoolString name, StringView fragmentEntry, StringView define) {
        const Optional<ShaderToolPaths> tools = FindShaderToolPaths();
        if (!tools) {
            ADD_FAILURE() << "no slangc to compile the tests' shader with";
            return {};
        }
        const TestTempFolder folder("GpuSingleDraw");
        const String sourceName = Format("{}.slang", name.ToStringView());
        ShaderCompileRequest request;
        request.descriptor.source = sourceName;
        request.descriptor.vertexEntry = "vsMain";
        request.descriptor.fragmentEntry = String(fragmentEntry);
        if (!define.empty()) {
            request.descriptor.defines.emplace_back(define);
        }
        request.sourcePath = folder.Write(sourceName.c_str(), String(kSource));
        for (const Path& layer : CoreManager::GetFileSystem().GetMountLayers(MountPoints::config)) {
            request.includeFolders.emplace_back((layer / ShaderContent::kFolder).CStr());
        }
        request.tools = *tools;
        const Path work = folder.Root() / "work";
        MakeDirectory(work);
        request.workFolder = work.CStr();
        request.forms = DesktopRunForms();
        std::expected<CompiledShader, String> compiled = CompileShader(name.ToStringView(), request);
        if (!compiled) {
            ADD_FAILURE() << compiled.error().c_str();
            return {};
        }
        return std::move(*compiled);
    }

    /// Gives the library the shader @p name when it has none: a page's cooked stand-in, else the one compiled once per process and kept in @p kept
    inline void Provide(PoolString name, StringView fragmentEntry, StringView define, Optional<CompiledShader>& kept) {
        ShaderLibrary& library = CoreManager::GetShaderLibrary();
        if (library.Find(name) != nullptr) {
            return;
        }
        if (!kept) {
            kept = GpuBackend::CookedShader(name.ToStringView());
        }
        if (!kept) {
            kept = Compile(name, fragmentEntry, define);
        }
        if (kept) {
            library.Add(*kept);
        }
    }

    /// Opaque or see-through meshes of Vertex3D, Lambert light, its Frame block FrameConstants
    inline PipelineDesc MakeSingleLitPipelineDesc() {
        static Optional<CompiledShader> kept;
        const PoolString shader = Shaders().lit;
        Provide(shader, "fsMain", {}, kept);
        PipelineDesc desc;
        desc.shader = shader;
        desc.vertexLayout = MakeVertex3DLayout();
        desc.cullMode = CullMode::Back;
        desc.depthTest = true;
        desc.depthWrite = true;
        desc.depthCompare = DepthCompare::Less;
        desc.blend = BlendMode::Alpha;
        desc.depthFormat = DepthFormat::Depth32Float;
        desc.frameConstantsSize = sizeof(FrameConstants);
        desc.drawConstantsSize = sizeof(SingleDrawConstants);
        desc.debugName = shader;
        return desc;
    }

    /// The lit one that reads a shadow map in texture slot 1, its Frame block ShadowedFrameConstants
    inline PipelineDesc MakeSingleShadowedLitPipelineDesc() {
        static Optional<CompiledShader> kept;
        PipelineDesc desc = MakeSingleLitPipelineDesc();
        const PoolString shader = Shaders().shadowedLit;
        Provide(shader, "fsMain", "SHADOWED", kept);
        desc.shader = shader;
        desc.frameConstantsSize = sizeof(ShadowedFrameConstants);
        desc.debugName = shader;
        return desc;
    }

    /// Depth only, what draws a shadow map, its Frame block ShadowPassConstants
    inline PipelineDesc MakeSingleShadowDepthPipelineDesc() {
        static Optional<CompiledShader> kept;
        const PoolString shader = Shaders().shadowDepth;
        Provide(shader, {}, "DEPTH_ONLY", kept);
        PipelineDesc desc;
        desc.shader = shader;
        desc.colorAttachment = false;
        desc.vertexLayout = MakeVertex3DLayout();
        desc.cullMode = CullMode::Back;
        desc.depthTest = true;
        desc.depthWrite = true;
        desc.depthCompare = DepthCompare::Less;
        desc.depthFormat = DepthFormat::Depth32Float;
        desc.frameConstantsSize = sizeof(ShadowPassConstants);
        desc.drawConstantsSize = sizeof(SingleDrawConstants);
        desc.debugName = shader;
        return desc;
    }

}  // namespace BECore::Tests::GpuSingleDraw
