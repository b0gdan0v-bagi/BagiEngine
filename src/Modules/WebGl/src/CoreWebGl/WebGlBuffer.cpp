#include "WebGlBuffer.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    IntrusivePtr<WebGlBuffer> WebGlBuffer::Create(WebGlObjects& objects, const BufferDesc& desc, Span<const std::byte> initial) {
        BE_PROFILE_SCOPE("WebGlBuffer::Create");
        WebGlHandles handles;
        if (desc.size > 0 && desc.size <= INT32_MAX && initial.size() <= desc.size) {
            handles.buffer = CreateWebGlBuffer(desc.usage, desc.size, GL_STATIC_DRAW);
        }
        if (handles.buffer == 0) {
            LOG_ERROR("WebGL: buffer '{}' of {} bytes cannot be made with {} bytes of initial data", desc.debugName.ToStringView(), desc.size, initial.size());
            return {};
        }
        if (!initial.empty()) {
            glBufferSubData(WebGlBufferTarget(desc.usage), 0, static_cast<GLsizeiptr>(initial.size()), initial.data());
        }
#ifndef __EMSCRIPTEN__
        // WebGL zeroes a new store, OpenGL ES 3.0 leaves it undefined
        if (initial.size() < desc.size) {
            const Vector<std::byte> zeros(desc.size - initial.size());
            glBufferSubData(WebGlBufferTarget(desc.usage), static_cast<GLintptr>(initial.size()), static_cast<GLsizeiptr>(zeros.size()), zeros.data());
        }
#endif
        return New<WebGlBuffer>(desc, objects, handles);
    }

}  // namespace BECore
