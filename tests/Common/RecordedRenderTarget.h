#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <cstdint>

namespace BECore::Tests {

    /// A render target that holds no pixels: a size and a colour format, for the recording renderer and device
    class RecordedRenderTarget : public IRenderTarget {
    public:
        RecordedRenderTarget(uint32_t width, uint32_t height, ColorFormat format) : _width(width), _height(height), _format(format) {}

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
            return nullptr;
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        ColorFormat _format = ColorFormat::Output;
    };

}  // namespace BECore::Tests
