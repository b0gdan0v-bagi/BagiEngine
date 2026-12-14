#include "WebGlImGuiRenderer.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreWebGl/WebGlProgram.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // The block of ImGui.slang
        struct ImGuiConstants {
            ImVec2 scale;
            ImVec2 translation;
        };

        constexpr GLuint kConstantsBinding = 0;
        // The vertex locations of ImGui.slang
        constexpr GLuint kPositionLocation = 0;
        constexpr GLuint kUvLocation = 1;
        constexpr GLuint kColorLocation = 2;
        constexpr const char* kBackendName = "imgui_impl_bagi_webgl";
        constexpr ImGuiBackendFlags kBackendFlags = ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
        // ImGui splits a draw list before an index reaches the largest value, which WebGL 2 would take for a primitive restart
        constexpr GLenum kIndexType = sizeof(ImDrawIdx) == sizeof(uint16_t) ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

        const void* AsOffset(size_t bytes) {
            return reinterpret_cast<const void*>(bytes);
        }

        // The attributes of the vertices that start @p offset bytes into the bound array buffer
        void PointAttributes(size_t offset) {
            constexpr auto kStride = static_cast<GLsizei>(sizeof(ImDrawVert));
            glVertexAttribPointer(kPositionLocation, 2, GL_FLOAT, GL_FALSE, kStride, AsOffset(offset + offsetof(ImDrawVert, pos)));
            glVertexAttribPointer(kUvLocation, 2, GL_FLOAT, GL_FALSE, kStride, AsOffset(offset + offsetof(ImDrawVert, uv)));
            glVertexAttribPointer(kColorLocation, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, AsOffset(offset + offsetof(ImDrawVert, col)));
        }

        void DestroyTexture(ImTextureData& texture) {
            const auto name = static_cast<GLuint>(texture.GetTexID());
            glDeleteTextures(1, &name);
            texture.SetTexID(ImTextureID_Invalid);
            texture.SetStatus(ImTextureStatus_Destroyed);
        }

    }  // namespace

    bool WebGlImGuiRenderer::Start(uint32_t maxTextureSide) {
        const Optional<WebGlShaderSources> sources = GetWebGlImGuiShaderSources();
        if (!sources) {
            LOG_ERROR("WebGL: ImGui's program: the shader library has no GlslEs form of ImGui");
            return false;
        }
        const std::expected<uint32_t, String> program = LinkWebGlProgram(*sources);
        if (!program) {
            LOG_ERROR("WebGL: ImGui's program: {}", program.error());
            return false;
        }
        _program = *program;
        // The program has one block, and its sampler stays on unit 0, where a uniform starts
        glUniformBlockBinding(_program, 0, kConstantsBinding);
        glGenBuffers(1, &_constants);
        glGenVertexArrays(1, &_vertexArray);
        glBindVertexArray(_vertexArray);
        glEnableVertexAttribArray(kPositionLocation);
        glEnableVertexAttribArray(kUvLocation);
        glEnableVertexAttribArray(kColorLocation);
        glBindVertexArray(0);

        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = kBackendName;
        io.BackendFlags |= kBackendFlags;
        ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        platformIo.Renderer_TextureMaxWidth = static_cast<int>(maxTextureSide);
        platformIo.Renderer_TextureMaxHeight = static_cast<int>(maxTextureSide);
        return true;
    }

    void WebGlImGuiRenderer::Stop() {
        if (!IsStarted()) {
            return;
        }
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
            // A texture of an atlas another context shares is that context's to destroy
            if (texture->RefCount == 1) {
                DestroyTexture(*texture);
            }
        }
        _geometry.Destroy();
        glDeleteVertexArrays(1, &_vertexArray);
        glDeleteBuffers(1, &_constants);
        glDeleteProgram(_program);
        _vertexArray = 0;
        _constants = 0;
        _program = 0;

        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~kBackendFlags;
        ImGui::GetPlatformIO().ClearRendererHandlers();
    }

    void WebGlImGuiRenderer::UpdateTexture(ImTextureData& texture) {
        BE_PROFILE_SCOPE("WebGl::ImGuiTexture");
        if (texture.Status == ImTextureStatus_WantDestroy) {
            // Not before a frame that does not draw it
            if (texture.UnusedFrames > 0) {
                DestroyTexture(texture);
            }
            return;
        }
        const bool create = texture.Status == ImTextureStatus_WantCreate;
        if (!create && texture.Status != ImTextureStatus_WantUpdates) {
            return;
        }
        ASSERT(texture.Format == ImTextureFormat_RGBA32, "ImGui makes RGBA textures unless asked for others");
        GLuint name = 0;
        if (create) {
            // Not sRGB: the texels are taken as they are, as the other backends take ImGui's atlas. Left bound for the upload
            name = CreateWebGlTexture(GL_RGBA8, static_cast<uint32_t>(texture.Width), static_cast<uint32_t>(texture.Height), 1);
            if (name == 0) {
                LOG_ERROR("WebGL: ImGui's texture of {} x {} could not be made", texture.Width, texture.Height);
                return;
            }
            texture.SetTexID(static_cast<ImTextureID>(name));
        } else {
            name = static_cast<GLuint>(texture.GetTexID());
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, name);
        }
        const int x = create ? 0 : texture.UpdateRect.x;
        const int y = create ? 0 : texture.UpdateRect.y;
        const int width = create ? texture.Width : texture.UpdateRect.w;
        const int height = create ? texture.Height : texture.UpdateRect.h;
        // The rows of the rect are as far apart as those of the whole texture
        glPixelStorei(GL_UNPACK_ROW_LENGTH, texture.Width);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, texture.GetPixelsAt(x, y));
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        texture.SetStatus(ImTextureStatus_OK);
    }

    void WebGlImGuiRenderer::SetUpState(const ImDrawData& drawData, uint32_t framebuffer, int width, int height) const {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, width, height);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_SCISSOR_TEST);
        glUseProgram(_program);

        ImGuiConstants constants;
        constants.scale = ImVec2(2.0f / drawData.DisplaySize.x, 2.0f / drawData.DisplaySize.y);
        constants.translation = ImVec2(-1.0f - drawData.DisplayPos.x * constants.scale.x, -1.0f - drawData.DisplayPos.y * constants.scale.y);
        glBindBuffer(GL_UNIFORM_BUFFER, _constants);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(constants), &constants, GL_STREAM_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, kConstantsBinding, _constants);
        glActiveTexture(GL_TEXTURE0);
    }

    void WebGlImGuiRenderer::Render(ImDrawData& drawData, uint32_t framebuffer) {
        if (drawData.Textures != nullptr) {
            for (ImTextureData* texture : *drawData.Textures) {
                if (texture->Status != ImTextureStatus_OK) {
                    UpdateTexture(*texture);
                }
            }
        }
        const auto width = static_cast<int>(drawData.DisplaySize.x * drawData.FramebufferScale.x);
        const auto height = static_cast<int>(drawData.DisplaySize.y * drawData.FramebufferScale.y);
        if (width <= 0 || height <= 0) {
            return;
        }
        _geometry.BeginFrame();
        SetUpState(drawData, framebuffer, width, height);

        for (const ImDrawList* list : drawData.CmdLists) {
            const Span<const std::byte> vertexBytes(reinterpret_cast<const std::byte*>(list->VtxBuffer.Data), static_cast<size_t>(list->VtxBuffer.size_in_bytes()));
            const Span<const std::byte> indexBytes(reinterpret_cast<const std::byte*>(list->IdxBuffer.Data), static_cast<size_t>(list->IdxBuffer.size_in_bytes()));
            if (vertexBytes.empty() || indexBytes.empty()) {
                continue;
            }
            // It unbinds the vertex array
            const Optional<WebGlFrameGeometry::Range> range = _geometry.Add(vertexBytes, indexBytes);
            if (!range) {
                continue;
            }
            glBindVertexArray(_vertexArray);
            glBindBuffer(GL_ARRAY_BUFFER, range->vertices);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, range->indices);

            for (const ImDrawCmd& command : list->CmdBuffer) {
                if (command.UserCallback != nullptr) {
                    if (command.UserCallback == ImDrawCallback_ResetRenderState) {
                        SetUpState(drawData, framebuffer, width, height);
                        glBindVertexArray(_vertexArray);
                        glBindBuffer(GL_ARRAY_BUFFER, range->vertices);
                    } else {
                        command.UserCallback(list, &command);
                    }
                    continue;
                }
                // The clip rect in pixels of the framebuffer, whose row 0 is ImGui's top
                const float left = std::max((command.ClipRect.x - drawData.DisplayPos.x) * drawData.FramebufferScale.x, 0.0f);
                const float top = std::max((command.ClipRect.y - drawData.DisplayPos.y) * drawData.FramebufferScale.y, 0.0f);
                const float right = std::min((command.ClipRect.z - drawData.DisplayPos.x) * drawData.FramebufferScale.x, static_cast<float>(width));
                const float bottom = std::min((command.ClipRect.w - drawData.DisplayPos.y) * drawData.FramebufferScale.y, static_cast<float>(height));
                const auto texture = static_cast<GLuint>(command.GetTexID());
                // The id of a render target whose backend is gone is 0
                if (right <= left || bottom <= top || texture == 0) {
                    continue;
                }
                glScissor(static_cast<GLint>(left), static_cast<GLint>(top), static_cast<GLsizei>(right - left), static_cast<GLsizei>(bottom - top));
                glBindTexture(GL_TEXTURE_2D, texture);
                // GL ES 3.0 adds no vertex offset at a draw: the attributes start that many vertices further instead
                PointAttributes(range->vertexOffset + command.VtxOffset * sizeof(ImDrawVert));
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(command.ElemCount), kIndexType, AsOffset(range->indexOffset + command.IdxOffset * sizeof(ImDrawIdx)));
            }
        }
        glBindVertexArray(0);
        // A texture left in the unit may be a render target, which a later pass draws into
        glBindTexture(GL_TEXTURE_2D, 0);
    }

}  // namespace BECore
