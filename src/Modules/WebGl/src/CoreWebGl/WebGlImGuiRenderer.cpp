#include "WebGlImGuiRenderer.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuBytes.h>
#include <CoreSDL/ImGuiDrawData.h>
#include <CoreWebGl/WebGlProgram.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr GLuint kConstantsBinding = 0;
        constexpr const char* kBackendName = "imgui_impl_bagi_webgl";
        // ImGui splits a draw list before an index reaches the largest value, which WebGL 2 would take for a primitive restart
        constexpr GLenum kIndexType = sizeof(ImDrawIdx) == sizeof(uint16_t) ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

        // The attributes of the vertices that start @p offset bytes into the bound array buffer
        void PointAttributes(size_t offset) {
            constexpr auto kStride = static_cast<GLsizei>(sizeof(ImDrawVert));
            glVertexAttribPointer(kImGuiPositionLocation, 2, GL_FLOAT, GL_FALSE, kStride, WebGlBufferOffset(offset + offsetof(ImDrawVert, pos)));
            glVertexAttribPointer(kImGuiUvLocation, 2, GL_FLOAT, GL_FALSE, kStride, WebGlBufferOffset(offset + offsetof(ImDrawVert, uv)));
            glVertexAttribPointer(kImGuiColorLocation, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, WebGlBufferOffset(offset + offsetof(ImDrawVert, col)));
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
        glEnableVertexAttribArray(kImGuiPositionLocation);
        glEnableVertexAttribArray(kImGuiUvLocation);
        glEnableVertexAttribArray(kImGuiColorLocation);
        glBindVertexArray(0);

        StartImGuiBackend(kBackendName, maxTextureSide);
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

        StopImGuiBackend();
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

        const ImGuiConstants constants = MakeImGuiConstants(drawData);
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
            const Span<const std::byte> vertexBytes = AsByteSpan(Span<const ImDrawVert>(list->VtxBuffer.Data, static_cast<size_t>(list->VtxBuffer.Size)));
            const Span<const std::byte> indexBytes = AsByteSpan(Span<const ImDrawIdx>(list->IdxBuffer.Data, static_cast<size_t>(list->IdxBuffer.Size)));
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
                const Optional<GpuPixelRect> scissor = ImGuiScissor(drawData, command, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
                const auto texture = static_cast<GLuint>(command.GetTexID());
                // The id of a render target whose backend is gone is 0
                if (!scissor || texture == 0) {
                    continue;
                }
                glScissor(static_cast<GLint>(scissor->x), static_cast<GLint>(scissor->y), static_cast<GLsizei>(scissor->width), static_cast<GLsizei>(scissor->height));
                glBindTexture(GL_TEXTURE_2D, texture);
                // GL ES 3.0 adds no vertex offset at a draw: the attributes start that many vertices further instead
                PointAttributes(range->vertexOffset + command.VtxOffset * sizeof(ImDrawVert));
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(command.ElemCount), kIndexType, WebGlBufferOffset(range->indexOffset + command.IdxOffset * sizeof(ImDrawIdx)));
            }
        }
        glBindVertexArray(0);
        // A texture left in the unit may be a render target, which a later pass draws into
        glBindTexture(GL_TEXTURE_2D, 0);
    }

}  // namespace BECore
