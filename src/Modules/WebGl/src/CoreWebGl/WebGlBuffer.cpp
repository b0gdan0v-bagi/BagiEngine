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
        // WebGL fills the rest with zeros
        if (!initial.empty()) {
            glBufferSubData(WebGlBufferTarget(desc.usage), 0, static_cast<GLsizeiptr>(initial.size()), initial.data());
        }
        return New<WebGlBuffer>(desc, objects, handles);
    }

}  // namespace BECore
