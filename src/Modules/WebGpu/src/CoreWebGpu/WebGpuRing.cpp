#include "WebGpuRing.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    Optional<WebGpuRingRange> WebGpuRing::Add(Span<const std::byte> bytes, uint64_t reserved) {
        const uint64_t size = std::max<uint64_t>(bytes.size(), reserved);
        for (; _current < _pages.size(); ++_current) {
            Page& page = _pages[_current];
            const uint64_t offset = (uint64_t{page.used} + _alignment - 1) / _alignment * _alignment;
            if (offset + size <= page.staging.size()) {
                break;
            }
        }
        if (_current == _pages.size()) {
            // A larger page is a power of two times the usual one, so that data that grows frame by frame makes few of them
            uint64_t pageBytes = _pageBytes;
            while (pageBytes < size) {
                pageBytes *= 2;
            }
            pageBytes = std::min(pageBytes, _maxBufferBytes / kWriteAlignment * kWriteAlignment);
            if (size > pageBytes) {
                LOG_ERROR("WebGPU: {} bytes of frame data are more than a buffer of the device holds", size);
                return {};
            }
            WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
            descriptor.usage = _usage | WGPUBufferUsage_CopyDst;
            descriptor.size = pageBytes;
            Page& page = _pages.emplace_back();
            page.buffer.reset(wgpuDeviceCreateBuffer(_device, &descriptor));
            page.staging.resize(static_cast<size_t>(pageBytes));
        }
        Page& page = _pages[_current];
        const auto offset = static_cast<uint32_t>((uint64_t{page.used} + _alignment - 1) / _alignment * _alignment);
        std::copy(bytes.begin(), bytes.end(), page.staging.begin() + offset);
        page.used = offset + static_cast<uint32_t>(size);
        return WebGpuRingRange{page.buffer.get(), offset, static_cast<uint32_t>(_current)};
    }

    void WebGpuRing::Upload(WGPUQueue queue) {
        for (Page& page : _pages) {
            if (page.used != 0) {
                const uint64_t written = (uint64_t{page.used} + kWriteAlignment - 1) / kWriteAlignment * kWriteAlignment;
                wgpuQueueWriteBuffer(queue, page.buffer.get(), 0, page.staging.data(), static_cast<size_t>(written));
            }
        }
    }

    void WebGpuRing::BeginFrame() {
        for (Page& page : _pages) {
            page.used = 0;
        }
        _current = 0;
    }

    void WebGpuRing::Destroy() {
        _pages.clear();
        _current = 0;
    }

    uint64_t WebGpuRing::GetCapacity() const {
        uint64_t capacity = 0;
        for (const Page& page : _pages) {
            capacity += page.staging.size();
        }
        return capacity;
    }

}  // namespace BECore
