#pragma once

#include <BECore/File/Path.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <Common/GpuBlockCases.h>
#include <Common/TempPath.h>
#include <cstdint>

// The suite of the shared cases of a topic in the executable being built. BE_GPU_SUITE_PREFIX comes from be_add_gpu_cases()
// (GpuCases.cmake); two levels, so that it is expanded before it is pasted
#define BE_GPU_SUITE_PASTE(prefix, topic) prefix##topic
#define BE_GPU_SUITE_EXPAND(prefix, topic) BE_GPU_SUITE_PASTE(prefix, topic)
#define BE_GPU_SUITE(topic) BE_GPU_SUITE_EXPAND(BE_GPU_SUITE_PREFIX, topic)

/// What a shared case needs of the backend of its executable, implemented by the *GpuTestBackend.cpp of each
namespace BECore::Tests::GpuBackend {

    /// Runs @p body with every backend the machine offers, started off screen with a back buffer of @p width x @p height and destroyed after
    /// @p body. Where there is none the case is skipped or failed, as the test support of the executable does
    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body);

    /// ForEach() for a case that destroys the backend: @p start starts it again, off screen at the same size on the same driver or adapter,
    /// and says whether it did
    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body);

    /// The loader of texture files of the backend, which loads for the active renderer
    IntrusivePtr<IResourceLoader> MakeTextureLoader();

    bool SamplesBlockFormat(IRenderer& renderer, TextureBlockFormat format);

    /// The block format the loader of @p renderer asks a cooked file for
    Optional<TextureBlockFormat> SampledBlockFormat(IRenderer& renderer);

    /// A texture of @p renderer from what was read of a picture, as its file loader makes one
    IntrusivePtr<ITexture> CreateFileTexture(IRenderer& renderer, PoolString path, const TextureImage& image);

    /// Pictures with their cooked files beside them: cooked into @p folder on a desktop, preloaded on a page, which has no encoder
    BlockPictures MakeBlockPictures(const TestTempFolder& folder);

    /// The frames a GPU may still be drawing
    uint32_t FramesInFlight();

    /// Whether the pictures are drawn by SwiftShader, a rasteriser in software. Asked inside the body of ForEach()
    bool DrawsOnSwiftShader();

    /// The pixels of a render target of @p renderer as the frames submitted so far left it, the top row first
    PixelBuffer ReadTarget(IRenderer& renderer, IRenderTarget& target);

    /// How much frame geometry the device of @p renderer holds room for
    uint64_t FrameGeometryCapacity(IRenderer& renderer);

    /// Where the executable finds tests/BECore/ModelData/sample_rig.glb
    Path SampleModelFile();

    /// Whether the backend logs a target call inside a pass of the device once, not at every call
    bool SaysATargetCallInsideAPassOnce();

    /// Whether a target of CreateRenderTarget() is opaque black before anything writes it. The pages give a transparent one, against the
    /// contract of the targets (SdlGpu/CLAUDE.md, "Targets")
    bool StartsTargetsOpaqueBlack();

    /// Whether an off-screen target of CreateRenderTarget() has an ImGui id
    bool ShowsOffscreenTargetsToImGui();

    /// Whether CreateTexture() and CreateRenderTarget() refuse a size the device cannot make, before they read pixels or ask for it
    bool RefusesImpossibleSizes();

    /// Whether a destroyed backend refuses to make a texture, and a restarted one neither draws nor reads what the earlier start made
    bool SurvivesWhatOutlivesDestroy();

    /// What the refusal of a pipeline says of a shader no layer has
    StringView UnknownShaderReason();

    /// Whether the executable can compile a shader a case writes while it runs. A page cannot: it has no shader tool
    bool CompilesShaders();

    /// Why a case that writes a shader is skipped where CompilesShaders() is false
    inline constexpr const char* kNoShaderCompilerMessage = "No shader compiler in this executable: the case writes a shader at run time";

    /// The shader @p name of a case as a cook would give it, for an executable that compiles none. Empty where the case compiles its own source
    Optional<CompiledShader> CookedShader(StringView name);

}  // namespace BECore::Tests::GpuBackend
