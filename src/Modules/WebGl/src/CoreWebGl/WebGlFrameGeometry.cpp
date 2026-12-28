#include "WebGlFrameGeometry.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/NumberUtils.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        constexpr uint64_t kFirstCapacity = 64 * 1024;
        // A vertex attribute and a 32-bit index start at a multiple of this
        constexpr uint64_t kOffsetAlignment = 4;

    }  // namespace

    void WebGlFrameGeometry::Destroy() {
        for (Stream& stream : _vertices) {
            Release(stream);
        }
        for (Stream& stream : _indices) {
            Release(stream);
        }
        for (Stream& stream : _instances) {
            Release(stream);
        }
        ReleaseOutgrown();
        _current = 0;
    }

    void WebGlFrameGeometry::BeginFrame() {
        _current = (_current + 1) % kFrameCount;
        _vertices[_current].used = 0;
        _indices[_current].used = 0;
        _instances[_current].used = 0;
        ReleaseOutgrown();
    }

    Optional<WebGlFrameGeometry::Range> WebGlFrameGeometry::Add(Span<const std::byte> vertices, Span<const std::byte> indices) {
        // An index buffer is bound into the vertex array that is bound
        glBindVertexArray(0);
        const Optional<uint32_t> vertexOffset = Append(_vertices[_current], BufferUsage::Vertex, vertices);
        const Optional<uint32_t> indexOffset = Append(_indices[_current], BufferUsage::Index, indices);
        if (!vertexOffset || !indexOffset) {
            return {};
        }
        return Range{_vertices[_current].buffer, *vertexOffset, _indices[_current].buffer, *indexOffset};
    }

    Optional<WebGlFrameGeometry::InstanceRange> WebGlFrameGeometry::AddInstances(Span<const std::byte> bytes) {
        const Optional<uint32_t> offset = Append(_instances[_current], BufferUsage::Vertex, bytes, &_outgrown);
        if (!offset) {
            return {};
        }
        return InstanceRange{_instances[_current].buffer, *offset};
    }

    uint64_t WebGlFrameGeometry::GetCapacity() const {
        uint64_t bytes = 0;
        for (const Stream& stream : _vertices) {
            bytes += stream.capacity;
        }
        for (const Stream& stream : _indices) {
            bytes += stream.capacity;
        }
        for (const Stream& stream : _instances) {
            bytes += stream.capacity;
        }
        return bytes;
    }

    Optional<uint32_t> WebGlFrameGeometry::Append(Stream& stream, BufferUsage usage, Span<const std::byte> bytes, Vector<uint32_t>* outgrown) {
        const uint64_t offset = AlignUp(uint64_t{stream.used}, kOffsetAlignment);
        const uint64_t end = offset + bytes.size();
        if (end > stream.capacity) {
            // Room for the whole frame, the sets in the buffer left behind included. GL keeps a deleted one for the draws already made of it
            const uint64_t capacity = std::max({end, 2 * uint64_t{stream.capacity}, kFirstCapacity});
            const uint32_t buffer = capacity <= INT32_MAX ? CreateWebGlBuffer(usage, static_cast<uint32_t>(capacity), GL_STREAM_DRAW) : 0;
            if (buffer == 0) {
                LOG_ERROR("WebGL: no frame geometry buffer of {} bytes can be made", capacity);
                return {};
            }
            if (outgrown != nullptr && stream.buffer != 0) {
                outgrown->push_back(stream.buffer);
            } else {
                glDeleteBuffers(1, &stream.buffer);
            }
            stream.buffer = buffer;
            stream.capacity = static_cast<uint32_t>(capacity);
        }
        glBindBuffer(WebGlBufferTarget(usage), stream.buffer);
        glBufferSubData(WebGlBufferTarget(usage), static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes.size()), bytes.data());
        stream.used = static_cast<uint32_t>(end);
        return static_cast<uint32_t>(offset);
    }

    void WebGlFrameGeometry::Release(Stream& stream) {
        // GL ignores the name 0
        glDeleteBuffers(1, &stream.buffer);
        stream = {};
    }

    void WebGlFrameGeometry::ReleaseOutgrown() {
        glDeleteBuffers(static_cast<GLsizei>(_outgrown.size()), _outgrown.data());
        _outgrown.clear();
    }

}  // namespace BECore
