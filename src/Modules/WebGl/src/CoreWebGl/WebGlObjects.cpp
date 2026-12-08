#include "WebGlObjects.h"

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

    WebGlObjects::~WebGlObjects() {
        Destroy();
    }

    void WebGlObjects::Destroy() {
        for (WebGlOwnedHandles* owner : _owners) {
            owner->_handles.Release();
            owner->_objects = nullptr;
        }
        _owners.clear();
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
