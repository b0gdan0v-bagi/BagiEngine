#include "WebGlProgram.h"

#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        constexpr GLsizei kInfoLogBytes = 1024;

        std::expected<GLuint, String> CompileStage(GLenum stage, StringView source) {
            const GLuint shader = glCreateShader(stage);
            const char* text = source.data();
            const auto length = static_cast<GLint>(source.size());
            glShaderSource(shader, 1, &text, &length);
            glCompileShader(shader);
            GLint compiled = GL_FALSE;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
            if (compiled != GL_TRUE) {
                Array<char, kInfoLogBytes> log{};
                glGetShaderInfoLog(shader, kInfoLogBytes, nullptr, log.data());
                glDeleteShader(shader);
                return std::unexpected(Format("the {} stage does not compile: {}", stage == GL_VERTEX_SHADER ? "vertex" : "fragment", log.data()));
            }
            return shader;
        }

    }  // namespace

    std::expected<uint32_t, String> LinkWebGlProgram(const WebGlShaderSources& sources) {
        const std::expected<GLuint, String> vertex = CompileStage(GL_VERTEX_SHADER, sources.vertex);
        if (!vertex) {
            return std::unexpected(vertex.error());
        }
        const std::expected<GLuint, String> fragment = CompileStage(GL_FRAGMENT_SHADER, sources.fragment);
        if (!fragment) {
            glDeleteShader(*vertex);
            return std::unexpected(fragment.error());
        }
        const GLuint program = glCreateProgram();
        glAttachShader(program, *vertex);
        glAttachShader(program, *fragment);
        glLinkProgram(program);
        // Flagged only: GL keeps a shader for as long as a program holds it
        glDeleteShader(*vertex);
        glDeleteShader(*fragment);
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) {
            Array<char, kInfoLogBytes> log{};
            glGetProgramInfoLog(program, kInfoLogBytes, nullptr, log.data());
            glDeleteProgram(program);
            return std::unexpected(Format("the program does not link: {}", log.data()));
        }
        return program;
    }

}  // namespace BECore
