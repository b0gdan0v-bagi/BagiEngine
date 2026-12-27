#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <cstdint>

namespace BECore::Tests {

    /// A render target that holds no pixels: a size and a colour format, for the recording renderer and device. With @p shownByImGui it has a texture id
    /// (itself), so a widget can put it on screen.
    class RecordedRenderTarget : public IRenderTarget {
    public:
        RecordedRenderTarget(uint32_t width, uint32_t height, ColorFormat format, bool shownByImGui = false) : _width(width), _height(height), _format(format), _shownByImGui(shownByImGui) {}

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
        uint32_t _width = 0;
        uint32_t _height = 0;
        ColorFormat _format = ColorFormat::Output;
        bool _shownByImGui = false;
    };

}  // namespace BECore::Tests
