#include "WebGlObjects.h"

#include <CoreWebGl/WebGlRenderTarget.h>
#include <GLES3/gl3.h>

namespace BECore {

    void WebGlHandles::Release() {
        // GL ignores the name 0
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &texture);
        glDeleteBuffers(1, &buffer);
        glDeleteProgram(program);
        *this = {};
    }

    WebGlObjects::~WebGlObjects() {
        Destroy();
    }

    void WebGlObjects::Destroy() {
        _owners.ReleaseAll([](WebGlHandles& handles) { handles.Release(); });
        _targets.clear();
    }

    void WebGlObjects::Lose() {
        _owners.ForEach([](WebGlHandles& handles) { handles = {}; });
    }

    void WebGlObjects::DisownEmpty() {
        _owners.DisownIf([](const WebGlHandles& handles) { return handles.IsEmpty(); });
        _targets.erase(std::remove_if(_targets.begin(), _targets.end(), [](const WebGlRenderTarget* target) { return target->GetGlFramebuffer() == 0; }), _targets.end());
    }

    void WebGlObjects::AddTarget(WebGlRenderTarget& target) {
        _targets.push_back(&target);
    }

    void WebGlObjects::RemoveTarget(WebGlRenderTarget& target) {
        const auto found = std::find(_targets.begin(), _targets.end(), &target);
        if (found != _targets.end()) {
            _targets.erase_unsorted(found);
        }
    }

    void WebGlObjects::Adopt(WebGlOwnedHandles& owned) {
        _owners.Add(owned);
    }

    void WebGlObjects::Release(WebGlOwnedHandles& owned) {
        _owners.Release(owned, [](WebGlHandles& handles) { handles.Release(); });
    }

}  // namespace BECore
