#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <Common/LiveCounts.h>
#include <cstdint>
#include <utility>

namespace BECore::Tests {

    /// A render target that holds no pixels: a size and a colour format, for the recording renderer and device. With @p shownByImGui it has a texture id
    /// (itself), so a widget can put it on screen.
    class RecordedRenderTarget : public IRenderTarget {
    public:
        RecordedRenderTarget(uint32_t width, uint32_t height, ColorFormat format, bool shownByImGui = false, IntrusivePtr<LiveCounts> live = {}, LiveKind kind = LiveKind::ColorTarget)
            : _width(width), _height(height), _format(format), _shownByImGui(shownByImGui), _live(std::move(live), kind, uint64_t{width} * height * BytesPerPixel(format)) {}

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        ColorFormat GetColorFormat() const override {
            return _format;
        }
        void* GetImGuiTextureId() const override {
            return _shownByImGui ? const_cast<RecordedRenderTarget*>(this) : nullptr;
        }

    private:
        static uint64_t BytesPerPixel(ColorFormat format) {
            return format == ColorFormat::Rgba16Float ? 4 * sizeof(uint16_t) : 4;
        }

        uint32_t _width = 0;
        uint32_t _height = 0;
        ColorFormat _format = ColorFormat::Output;
        bool _shownByImGui = false;
        LiveEntry _live;
    };

}  // namespace BECore::Tests
