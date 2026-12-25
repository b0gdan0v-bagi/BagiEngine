#include "WebGlStorage.h"

// clang-format off: gl2ext.h has no types of its own, so gl3.h stands before it
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
// clang-format on
#ifdef __EMSCRIPTEN__
#include <emscripten/html5_webgl.h>
#endif

namespace BECore {

    namespace {

        // The extension that brings the blocks of @p format; null for what the API has without one
        const char* BlockExtension(TextureBlockFormat format) {
            switch (format) {
#ifdef __EMSCRIPTEN__
                case TextureBlockFormat::Astc4x4:
                    return "WEBGL_compressed_texture_astc";
                case TextureBlockFormat::Bc7:
                    return "EXT_texture_compression_bptc";
                case TextureBlockFormat::Etc2Rgba8:
                    return "WEBGL_compressed_texture_etc";
#else
                case TextureBlockFormat::Astc4x4:
                    return "GL_KHR_texture_compression_astc_ldr";
                case TextureBlockFormat::Bc7:
                    return "GL_EXT_texture_compression_bptc";
                case TextureBlockFormat::Etc2Rgba8:
                    break;  // core in OpenGL ES 3.0; a page's WebGL 2 alone leaves it to an extension
#endif
            }
            return nullptr;
        }

        GLint ToGlWrap(TextureWrap wrap) {
            switch (wrap) {
                case TextureWrap::Clamp:
                    return GL_CLAMP_TO_EDGE;
                case TextureWrap::Repeat:
                    return GL_REPEAT;
                case TextureWrap::Mirror:
                    return GL_MIRRORED_REPEAT;
            }
            return GL_CLAMP_TO_EDGE;
        }

#ifndef __EMSCRIPTEN__
        bool HasGlExtension(StringView name) {
            GLint count = 0;
            glGetIntegerv(GL_NUM_EXTENSIONS, &count);
            for (GLint index = 0; index < count; ++index) {
                const auto* extension = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(index)));
                if (extension && name == StringView{extension}) {
                    return true;
                }
            }
            return false;
        }
#endif

    }  // namespace

    uint32_t WebGlBlockFormat(TextureBlockFormat format) {
        switch (format) {
            case TextureBlockFormat::Astc4x4:
                return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR;
            case TextureBlockFormat::Bc7:
                return GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_EXT;
            case TextureBlockFormat::Etc2Rgba8:
                break;
        }
        return GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC;
    }

    bool EnableWebGlBlockFormat(TextureBlockFormat format) {
        const char* extension = BlockExtension(format);
#ifdef __EMSCRIPTEN__
        return extension && emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), extension);
#else
        return !extension || HasGlExtension(extension);
#endif
    }

    bool EnableWebGlFloatTargets() {
#ifdef __EMSCRIPTEN__
        return emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), "EXT_color_buffer_float");
#else
        return HasGlExtension("GL_EXT_color_buffer_float");
#endif
    }

    uint32_t EnableWebGlAnisotropy() {
#ifdef __EMSCRIPTEN__
        const bool enabled = emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), "EXT_texture_filter_anisotropic");
#else
        const bool enabled = HasGlExtension("GL_EXT_texture_filter_anisotropic");
#endif
        GLfloat limit = 1.0f;
        if (enabled) {
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &limit);
        }
        return ClampAnisotropy(static_cast<uint32_t>(limit), kMaxTextureAnisotropy);
    }

    uint32_t CreateWebGlSampler(const TextureSampling& sampling) {
        GLuint sampler = 0;
        glGenSamplers(1, &sampler);
        if (sampler == 0) {
            return 0;
        }
        glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, ToGlWrap(sampling.wrap.u));
        glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, ToGlWrap(sampling.wrap.v));
        // The parameter of an extension that may be off
        if (sampling.anisotropy > 1) {
            glSamplerParameterf(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT, static_cast<GLfloat>(sampling.anisotropy));
        }
        return sampler;
    }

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
