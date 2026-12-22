#include "WebGpuReadback.h"


namespace BECore {

    namespace {

        constexpr uint32_t kBytesPerPixel = 4;
        constexpr uint8_t kOpaqueAlpha = 255;
        // What a copy of a texture into a buffer asks of the start of each row (the API's, which the header gives no name)
        constexpr uint32_t kCopyRowAlignment = 256;

    }  // namespace

    IntrusivePtr<WebGpuReadback> WebGpuReadback::Record(WGPUDevice device, WGPUCommandEncoder encoder, WGPUTexture texture, uint32_t width, uint32_t height, bool opaque, CaptureCallback callback) {
        IntrusivePtr<WebGpuReadback> readback = New<WebGpuReadback>();
        readback->_width = width;
        readback->_height = height;
        readback->_rowBytes = (width * kBytesPerPixel + kCopyRowAlignment - 1) / kCopyRowAlignment * kCopyRowAlignment;
        readback->_opaque = opaque;
        readback->_callback = std::move(callback);

        WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
        descriptor.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
        descriptor.size = readback->GetByteSize();
        readback->_buffer.reset(wgpuDeviceCreateBuffer(device, &descriptor));

        WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        source.texture = texture;
        WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        destination.layout.bytesPerRow = readback->_rowBytes;
        destination.layout.rowsPerImage = height;
        destination.buffer = readback->_buffer.get();
        const WGPUExtent3D size{width, height, 1};
        wgpuCommandEncoderCopyTextureToBuffer(encoder, &source, &destination, &size);
        return readback;
    }

    void WebGpuReadback::Map() {
        WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = &WebGpuReadback::OnMapped;
        // The browser holds a reference until it answers
        callback.userdata1 = IntrusivePtr<WebGpuReadback>(this).Detach();
        wgpuBufferMapAsync(_buffer.get(), WGPUMapMode_Read, 0, GetByteSize(), callback);
    }

    void WebGpuReadback::OnMapped(WGPUMapAsyncStatus status, WGPUStringView message, void* readback, void* /*unused*/) {
        const IntrusivePtr<WebGpuReadback> self(static_cast<WebGpuReadback*>(readback), kAdoptRef);
        self->Finish(status, message);
    }

    void WebGpuReadback::Finish(WGPUMapAsyncStatus status, WGPUStringView message) {
        if (!_callback) {
            _buffer.reset();
            return;
        }
        CaptureResult result = status == WGPUMapAsyncStatus_Success ? CopyPixels() : std::unexpected(Format("the read-back failed: {}", FromWebGpu(message)));
        _buffer.reset();
        // Last: the callback may call the renderer
        CaptureCallback callback = std::move(_callback);
        callback(std::move(result));
    }

    CaptureResult WebGpuReadback::CopyPixels() const {
        const auto* mapped = static_cast<const uint8_t*>(wgpuBufferGetConstMappedRange(_buffer.get(), 0, GetByteSize()));
        if (!mapped) {
            return std::unexpected(String("the read-back gave no memory"));
        }
        PixelBuffer image{_width, _height, {}};
        const size_t packedRow = static_cast<size_t>(_width) * kBytesPerPixel;
        image.rgba.resize(packedRow * _height);
        for (uint32_t row = 0; row < _height; ++row) {
            std::copy_n(mapped + static_cast<size_t>(row) * _rowBytes, packedRow, image.rgba.data() + row * packedRow);
        }
        if (_opaque) {
            for (size_t alpha = kBytesPerPixel - 1; alpha < image.rgba.size(); alpha += kBytesPerPixel) {
                image.rgba[alpha] = kOpaqueAlpha;
            }
        }
        return image;
    }

}  // namespace BECore
