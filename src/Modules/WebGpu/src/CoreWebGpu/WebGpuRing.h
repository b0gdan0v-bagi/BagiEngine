#pragma once

#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Where WebGpuRing::Add() put its bytes
    struct WebGpuRingRange {
        WGPUBuffer buffer = nullptr;
        uint32_t offset = 0;
        /// Of the ring, the same buffer for as long as the ring lives
        uint32_t page = 0;
    };

    /**
     * Buffers for data that lives for one frame. The bytes are gathered on the CPU and written by Upload(), which comes before the submit of
     * the frame's commands: a write of the queue lands before the whole submit, so nothing is written twice within a frame, and the pages
     * of a frame are free for the next one. A page that has no room is followed by another, and pages are kept, so a steady frame makes
     * none.
     */
    class WebGpuRing {
    public:
        WebGpuRing(WGPUBufferUsage usage, uint32_t pageBytes) : _usage(usage), _pageBytes(pageBytes) {}

        /// Every range starts at a multiple of @p alignment, a power of two of at least 4; a page is at most @p maxBufferBytes
        void Initialize(WGPUDevice device, uint32_t alignment, uint64_t maxBufferBytes) {
            _device = device;
            _alignment = alignment;
            _maxBufferBytes = maxBufferBytes;
        }

        /// Nothing (logged) when the range is more than a buffer of the device holds. It takes @p reserved bytes when that is more than
        /// @p bytes: what a binding of a fixed size reads past them lies inside the buffer
        [[nodiscard]] Optional<WebGpuRingRange> Add(Span<const std::byte> bytes, uint64_t reserved = 0);

        /// Writes what was added since BeginFrame()
        void Upload(WGPUQueue queue);

        /// A new frame: what the ranges handed out so far name is written over
        void BeginFrame();

        /// Destroys the buffers
        void Destroy();

        /// The bytes of all pages
        [[nodiscard]] uint64_t GetCapacity() const;

    private:
        // A write of the queue and the size of a buffer are multiples of this
        static constexpr uint64_t kWriteAlignment = 4;

        struct Page {
            WebGpuOwnBufferPtr buffer;
            Vector<std::byte> staging;
            uint32_t used = 0;
        };

        WGPUDevice _device = nullptr;
        WGPUBufferUsage _usage = WGPUBufferUsage_None;
        uint32_t _pageBytes = 0;
        uint32_t _alignment = static_cast<uint32_t>(kWriteAlignment);
        uint64_t _maxBufferBytes = 0;
        Vector<Page> _pages;
        size_t _current = 0;
    };

}  // namespace BECore
