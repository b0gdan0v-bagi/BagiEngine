#include "SdlGpuFrameGeometry.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Memory/MemTag.h>
#include <SDL3/SDL_gpu.h>

namespace BECore {

    namespace {

        // Metal on macOS copies into a buffer and binds a vertex buffer at multiples of this
        constexpr uint64_t kAlignment = 4;
        constexpr uint64_t kFirstCapacity = 256 * 1024;

    }  // namespace

    void SdlGpuFrameGeometry::Destroy() {
        EndCopyPass();
        if (_copies) {
            SDL_CancelGPUCommandBuffer(_copies);
            _copies = nullptr;
        }
        Release(_vertices);
        Release(_indices);
        Release(_instances);
        ReleaseOutgrown();
        for (Stream& stream : _storage) {
            Release(stream);
        }
        _storage.clear();
        _storageUsed = 0;
        _device = nullptr;
        _failures = nullptr;
    }

    void SdlGpuFrameGeometry::BeginFrame() {
        _vertices.used = 0;
        _indices.used = 0;
        _instances.used = 0;
        _storageUsed = 0;
        ReleaseOutgrown();
    }

    Optional<SdlGpuFrameGeometry::Range> SdlGpuFrameGeometry::Add(Span<const std::byte> vertices, Span<const std::byte> indices) {
        SDL_GPUCopyPass* pass = EnsureCopyPass();
        if (!pass) {
            return {};
        }
        const Optional<uint32_t> vertexOffset = Append(*pass, _vertices, SDL_GPU_BUFFERUSAGE_VERTEX, vertices);
        const Optional<uint32_t> indexOffset = vertexOffset ? Append(*pass, _indices, SDL_GPU_BUFFERUSAGE_INDEX, indices) : Optional<uint32_t>{};
        if (!indexOffset) {
            return {};
        }
        return Range{_vertices.buffer, *vertexOffset, _indices.buffer, *indexOffset};
    }

    Optional<SdlGpuFrameGeometry::InstanceRange> SdlGpuFrameGeometry::AddInstances(Span<const std::byte> bytes) {
        SDL_GPUCopyPass* pass = EnsureCopyPass();
        if (!pass) {
            return {};
        }
        const Optional<uint32_t> offset = Append(*pass, _instances, SDL_GPU_BUFFERUSAGE_VERTEX, bytes);
        if (!offset) {
            return {};
        }
        return InstanceRange{_instances.buffer, *offset};
    }

    SDL_GPUBuffer* SdlGpuFrameGeometry::AddStorage(Span<const std::byte> bytes) {
        SDL_GPUCopyPass* pass = EnsureCopyPass();
        if (!pass) {
            return nullptr;
        }
        if (_storageUsed == _storage.size()) {
            _storage.emplace_back();
        }
        Stream& stream = _storage[_storageUsed];
        stream.used = 0;  // the buffer is this block's alone, so the copy cycles it
        if (!Append(*pass, stream, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, bytes)) {
            return nullptr;
        }
        ++_storageUsed;
        return stream.buffer;
    }

    uint64_t SdlGpuFrameGeometry::GetCapacity() const {
        uint64_t total = uint64_t{_vertices.capacity} + _indices.capacity + _instances.capacity;
        for (const Stream& stream : _storage) {
            total += stream.capacity;
        }
        return total;
    }

    SDL_GPUCopyPass* SdlGpuFrameGeometry::EnsureCopyPass() {
        if (_pass) {
            return _pass;
        }
        if (!_copies) {
            BE_MEM_TAG(Driver);
            _copies = SDL_AcquireGPUCommandBuffer(_device);
        }
        _pass = _copies ? SDL_BeginGPUCopyPass(_copies) : nullptr;
        if (!_pass && _failures->Fail()) {
            LOG_ERROR("SDL GPU: the frame geometry cannot be copied: {}", SDL_GetError());
        }
        return _pass;
    }

    void SdlGpuFrameGeometry::EndCopyPass() {
        if (_pass) {
            SDL_EndGPUCopyPass(_pass);
            _pass = nullptr;
        }
    }

    void SdlGpuFrameGeometry::Submit() {
        // A set waits only behind a first one, which opened the pass
        if (_pass) {
            RecordCopy(*_pass, _vertices, false);
            RecordCopy(*_pass, _indices, false);
            RecordCopy(*_pass, _instances, false);
        }
        EndCopyPass();
        if (!_copies) {
            return;
        }
        bool submitted = false;
        {
            BE_MEM_TAG(Driver);
            submitted = SDL_SubmitGPUCommandBuffer(_copies);
        }
        if (!submitted && _failures->Fail()) {
            LOG_ERROR("SDL GPU: the frame geometry was not submitted: {}", SDL_GetError());
        }
        _copies = nullptr;
    }

    Optional<uint32_t> SdlGpuFrameGeometry::Append(SDL_GPUCopyPass& pass, Stream& stream, uint32_t usage, Span<const std::byte> bytes) {
        const uint64_t size = AlignUp(static_cast<uint64_t>(bytes.size()), kAlignment);
        if (stream.used + size > stream.capacity && !Grow(pass, stream, usage, stream.used + size)) {
            return {};
        }
        // The first copy of a frame cycles, since earlier frames may still read. A later one goes beside it: cycling would have SDL keep a whole
        // buffer for every set
        const bool cycle = stream.used == 0;
        auto* mapped = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(_device, stream.source, cycle));
        if (!mapped) {
            if (_failures->Fail()) {
                LOG_ERROR("SDL GPU: the transfer buffer of the frame geometry cannot be mapped: {}", SDL_GetError());
            }
            return {};
        }
        std::memcpy(mapped + stream.used, bytes.data(), bytes.size());
        SDL_UnmapGPUTransferBuffer(_device, stream.source);
        const uint32_t offset = stream.used;
        stream.used += static_cast<uint32_t>(size);
        if (cycle) {
            stream.recorded = 0;
            RecordCopy(pass, stream, true);
        }
        return offset;
    }

    void SdlGpuFrameGeometry::RecordCopy(SDL_GPUCopyPass& pass, Stream& stream, bool cycle) {
        if (stream.used <= stream.recorded) {
            return;
        }
        const SDL_GPUTransferBufferLocation from{stream.source, stream.recorded};
        const SDL_GPUBufferRegion to{stream.buffer, stream.recorded, stream.used - stream.recorded};
        {
            BE_MEM_TAG(Driver);
            SDL_UploadToGPUBuffer(&pass, &from, &to, cycle);
        }
        stream.recorded = stream.used;
    }

    bool SdlGpuFrameGeometry::Grow(SDL_GPUCopyPass& pass, Stream& stream, uint32_t usage, uint64_t needed) {
        BE_PROFILE_SCOPE("SdlGpuFrameGeometry::Grow");
        const uint64_t capacity = std::max({uint64_t{stream.capacity} * 2, needed, kFirstCapacity});
        if (capacity > UINT32_MAX) {
            if (_failures->Fail()) {
                LOG_ERROR("SDL GPU: a frame geometry of {} bytes is more than a buffer holds", needed);
            }
            return false;
        }
        Stream bigger;
        bigger.capacity = static_cast<uint32_t>(capacity);

        SDL_GPUBufferCreateInfo bufferInfo{};
        bufferInfo.usage = usage;
        bufferInfo.size = bigger.capacity;
        bigger.buffer = SDL_CreateGPUBuffer(_device, &bufferInfo);

        SDL_GPUTransferBufferCreateInfo sourceInfo{};
        sourceInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        sourceInfo.size = bigger.capacity;
        bigger.source = bigger.buffer ? SDL_CreateGPUTransferBuffer(_device, &sourceInfo) : nullptr;

        if (!bigger.source) {
            if (_failures->Fail()) {
                LOG_ERROR("SDL GPU: no buffers of {} bytes for the frame geometry: {}", capacity, SDL_GetError());
            }
            Release(bigger);
            return false;
        }
        // What is already in the old ones is still drawn, so what waits is copied before they go. SDL destroys a released buffer only when no
        // command buffer uses it, but it must not be bound after the release, which a block of instances may still be
        RecordCopy(pass, stream, false);
        if (&stream == &_instances && stream.buffer) {
            _outgrown.push_back(stream);
        } else {
            Release(stream);
        }
        stream = bigger;
        return true;
    }

    void SdlGpuFrameGeometry::Release(Stream& stream) {
        if (stream.buffer) {
            SDL_ReleaseGPUBuffer(_device, stream.buffer);
        }
        if (stream.source) {
            SDL_ReleaseGPUTransferBuffer(_device, stream.source);
        }
        stream = {};
    }

    void SdlGpuFrameGeometry::ReleaseOutgrown() {
        for (Stream& stream : _outgrown) {
            Release(stream);
        }
        _outgrown.clear();
    }

}  // namespace BECore
