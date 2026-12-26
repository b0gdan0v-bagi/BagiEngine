#include "WebGlFrameTimer.h"

#ifdef __EMSCRIPTEN__
#include <BECore/Logger/LogEvent.h>
// clang-format off: gl2ext.h has no types of its own, so gl3.h stands before it
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
// clang-format on
#include <emscripten/html5_webgl.h>
#endif

namespace BECore {

#ifdef __EMSCRIPTEN__
    namespace {

        constexpr double kNanosecondsPerMillisecond = 1.0e6;

    }  // namespace

    void WebGlFrameTimer::Create() {
        *this = {};
        _enabled = emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), "EXT_disjoint_timer_query_webgl2");
        if (!_enabled) {
            LOG_INFO("WebGlRendererBackend: no EXT_disjoint_timer_query_webgl2, so no GPU time");
            return;
        }
        glGenQueries(static_cast<GLsizei>(_queries.size()), _queries.data());
    }

    void WebGlFrameTimer::Destroy() {
        End();
        if (_enabled) {
            glDeleteQueries(static_cast<GLsizei>(_queries.size()), _queries.data());
        }
        *this = {};
    }

    void WebGlFrameTimer::Begin() {
        if (_enabled && !_open && _pending < _queries.size()) {
            glBeginQuery(GL_TIME_ELAPSED_EXT, _queries[(_first + _pending) % _queries.size()]);
            _open = true;
        }
    }

    void WebGlFrameTimer::End() {
        if (_open) {
            glEndQuery(GL_TIME_ELAPSED_EXT);
            _open = false;
            ++_pending;
        }
    }

    Optional<double> WebGlFrameTimer::Take() {
        Optional<double> newest;
        while (_pending > 0) {
            GLuint available = GL_FALSE;
            glGetQueryObjectuiv(_queries[_first], GL_QUERY_RESULT_AVAILABLE, &available);
            if (available == GL_FALSE) {
                break;
            }
            // 32 bits of nanoseconds are some seconds, far more than a frame
            GLuint nanoseconds = 0;
            glGetQueryObjectuiv(_queries[_first], GL_QUERY_RESULT, &nanoseconds);
            newest = static_cast<double>(nanoseconds) / kNanosecondsPerMillisecond;
            _first = (_first + 1) % _queries.size();
            --_pending;
        }
        if (newest) {
            // Reading the flag clears it
            GLint disjoint = GL_FALSE;
            glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
            if (disjoint != GL_FALSE) {
                _pending = 0;
                return std::nullopt;
            }
        }
        return newest;
    }
#else
    void WebGlFrameTimer::Create() {}

    void WebGlFrameTimer::Destroy() {}

    void WebGlFrameTimer::Begin() {}

    void WebGlFrameTimer::End() {}

    Optional<double> WebGlFrameTimer::Take() {
        return std::nullopt;
    }
#endif

}  // namespace BECore
