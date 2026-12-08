#include "WebGlStorage.h"

#include <GLES3/gl3.h>

namespace BECore {

    uint32_t CreateWebGlTexture(uint32_t internalFormat, uint32_t width, uint32_t height, uint32_t levels) {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        if (texture == 0) {
            return 0;
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexStorage2D(GL_TEXTURE_2D, static_cast<GLsizei>(levels), internalFormat, static_cast<GLsizei>(width), static_cast<GLsizei>(height));
        // The default filter is a mipmapped one, which a texture of one level cannot be sampled with
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return texture;
    }

    uint32_t CreateWebGlFramebuffer(uint32_t texture) {
        GLuint framebuffer = 0;
        glGenFramebuffers(1, &framebuffer);
        if (framebuffer == 0) {
            return 0;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &framebuffer);
            return 0;
        }
        return framebuffer;
    }

    void ClearWebGlColor(uint32_t framebuffer, const Vec4& linearColor) {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(linearColor.x, linearColor.y, linearColor.z, linearColor.w);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    uint32_t WebGlBufferTarget(BufferUsage usage) {
        return usage == BufferUsage::Index ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
    }

    uint32_t CreateWebGlBuffer(BufferUsage usage, uint32_t size, uint32_t hint) {
        GLuint buffer = 0;
        glGenBuffers(1, &buffer);
        if (buffer == 0) {
            return 0;
        }
        glBindVertexArray(0);
        glBindBuffer(WebGlBufferTarget(usage), buffer);
        glBufferData(WebGlBufferTarget(usage), static_cast<GLsizeiptr>(size), nullptr, hint);
        return buffer;
    }

}  // namespace BECore
