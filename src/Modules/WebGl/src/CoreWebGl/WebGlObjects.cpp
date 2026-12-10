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

    WebGlOwnedHandles::WebGlOwnedHandles(WebGlObjects& objects, const WebGlHandles& handles) : _objects(&objects), _handles(handles) {
        objects._owners.push_back(this);
    }

    WebGlOwnedHandles::~WebGlOwnedHandles() {
        if (_objects) {
            _objects->Release(*this);
        }
    }

    void WebGlOwnedHandles::Adopt(const WebGlHandles& handles) {
        ASSERT(_objects != nullptr && _handles.IsEmpty(), "only a resource its owner holds, emptied by WebGlObjects::Lose(), takes new names");
        _handles = handles;
    }

    WebGlObjects::~WebGlObjects() {
        Destroy();
    }

    void WebGlObjects::Destroy() {
        for (WebGlOwnedHandles* owner : _owners) {
            owner->_handles.Release();
            owner->_objects = nullptr;
        }
        _owners.clear();
        _targets.clear();
    }

    void WebGlObjects::Lose() {
        for (WebGlOwnedHandles* owner : _owners) {
            owner->_handles = {};
        }
    }

    void WebGlObjects::DisownEmpty() {
        const auto empty = [](const WebGlOwnedHandles* owner) { return owner->_handles.IsEmpty(); };
        for (WebGlOwnedHandles* owner : _owners) {
            if (empty(owner)) {
                owner->_objects = nullptr;
            }
        }
        _owners.erase(std::remove_if(_owners.begin(), _owners.end(), empty), _owners.end());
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

    void WebGlObjects::Release(WebGlOwnedHandles& owner) {
        owner._handles.Release();
        owner._objects = nullptr;
        const auto found = std::find(_owners.begin(), _owners.end(), &owner);
        if (found != _owners.end()) {
            _owners.erase_unsorted(found);
        }
    }

}  // namespace BECore
