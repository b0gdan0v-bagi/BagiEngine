#include "ScreenReflectionSource.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        // What the atlas and a level clear to: the draws replace every texel of a tile, the rest of the atlas is never read
        constexpr Color kClearColor{0, 0, 0, 0};

        uint32_t LevelSide(uint32_t pictureSide, uint32_t level) {
            return std::max(1u, pictureSide >> level);
        }

    }  // namespace

    PipelineDesc ScreenReflectionSource::MakeCopyPipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::screenReflectionCopy), 0, ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    PipelineDesc ScreenReflectionSource::MakeDownsamplePipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::screenReflectionDownsample), sizeof(ScreenReflectionSourceConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    Rect ScreenReflectionSource::GetTile(uint32_t width, uint32_t height, uint32_t level) {
        uint32_t top = 0;
        for (uint32_t above = 1; above < level; ++above) {
            top += LevelSide(height, above);
        }
        return Rect(static_cast<float>(level == 0 ? 0 : width), static_cast<float>(top), static_cast<float>(LevelSide(width, level)), static_cast<float>(LevelSide(height, level)));
    }

    Rect ScreenReflectionSource::GetAtlasRect(uint32_t width, uint32_t height) {
        // The column is higher than the picture only where a level of a tiny picture cannot shrink below a texel
        const Rect last = GetTile(width, height, kScreenReflectionBlurLevels);
        return Rect(0.0f, 0.0f, static_cast<float>(width + LevelSide(width, 1)), std::max(static_cast<float>(height), last.y + last.h));
    }

    std::expected<void, String> ScreenReflectionSource::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height) {
        if (width == 0 || height == 0) {
            return std::unexpected(String("ScreenReflectionSource: the picture is empty"));
        }
        if (!device.SupportsColorFormat(ColorFormat::Rgba16Float)) {
            return std::unexpected(String("ScreenReflectionSource: the device has no float color target"));
        }
        const auto make = [&device](IntrusivePtr<IGpuPipeline>& pipeline, const PipelineDesc& desc) -> std::expected<void, String> {
            if (pipeline) {
                return {};
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("ScreenReflectionSource: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
            return {};
        };
        if (auto made = make(_copy, MakeCopyPipelineDesc()); !made) {
            return made;
        }
        if (auto made = make(_downsample, MakeDownsamplePipelineDesc()); !made) {
            return made;
        }
        if (_width == width && _height == height) {
            return {};
        }

        Release();
        const auto makeTarget = [this, &renderer](IntrusivePtr<IRenderTarget>& target, const Rect& size) -> std::expected<void, String> {
            const uint32_t targetWidth = static_cast<uint32_t>(size.w);
            const uint32_t targetHeight = static_cast<uint32_t>(size.h);
            target = renderer.CreateColorTarget(targetWidth, targetHeight, ColorFormat::Rgba16Float);
            if (!target) {
                Release();
                return std::unexpected(Format("ScreenReflectionSource: no float target of {} x {}", targetWidth, targetHeight));
            }
            return {};
        };
        for (uint32_t level = 1; level <= kScreenReflectionBlurLevels; ++level) {
            if (auto made = makeTarget(_levels[level - 1], GetTile(width, height, level)); !made) {
                return made;
            }
        }
        if (auto made = makeTarget(_atlas, GetAtlasRect(width, height)); !made) {
            return made;
        }
        _width = width;
        _height = height;
        return {};
    }

    void ScreenReflectionSource::Record(IGpuDevice& device, IRenderTarget& hdr) {
        ASSERT(_atlas, "Record() follows a successful Prepare()");
        IRenderTarget* source = &hdr;
        for (const IntrusivePtr<IRenderTarget>& level : _levels) {
            BeginFullScreenPass(device, *_downsample, level.Get(), *source, PassLoadOp::Clear, kClearColor);
            const Vec2 texel{1.0f / static_cast<float>(source->GetWidth()), 1.0f / static_cast<float>(source->GetHeight())};
            SetFrameConstants(device, ScreenReflectionSourceConstants{texel});
            DrawFullScreenTriangle(device, level->GetWidth(), level->GetHeight());
            device.EndPass();
            source = level.Get();
        }

        BeginFullScreenPass(device, *_copy, _atlas.Get(), hdr, PassLoadOp::Clear, kClearColor);
        DrawFullScreenTriangle(device, GetTile(_width, _height, 0));
        for (uint32_t level = 1; level <= kScreenReflectionBlurLevels; ++level) {
            device.SetTargetTexture(0, *_levels[level - 1]);
            DrawFullScreenTriangle(device, GetTile(_width, _height, level));
        }
        device.EndPass();
    }

    void ScreenReflectionSource::Release() {
        _levels = {};
        _atlas = {};
        _width = 0;
        _height = 0;
    }

    void ScreenReflectionSource::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        RemakeIfShaderReplaced(device, library, seenRevision, _copy);
        RemakeIfShaderReplaced(device, library, seenRevision, _downsample);
    }

    void ScreenReflectionSource::Reset() {
        Release();
        _copy = {};
        _downsample = {};
    }

}  // namespace BECore
