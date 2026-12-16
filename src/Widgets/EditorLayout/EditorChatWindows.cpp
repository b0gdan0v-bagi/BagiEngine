#include "EditorChatWindows.h"

namespace BECore {

    EditorChatWindowHandle::~EditorChatWindowHandle() {
        Reset();
    }

    EditorChatWindowHandle::EditorChatWindowHandle(EditorChatWindowHandle&& other) noexcept : _token(other._token) {
        other._token = 0;
    }

    EditorChatWindowHandle& EditorChatWindowHandle::operator=(EditorChatWindowHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = other._token;
            other._token = 0;
        }
        return *this;
    }

    void EditorChatWindowHandle::Reset() {
        if (_token != 0) {
            // The registry may be gone already (a test destroys it); there is then nothing to unregister
            if (EditorChatWindows::IsInstanceCreated()) {
                EditorChatWindows::GetInstance().Unregister(_token);
            }
            _token = 0;
        }
    }

    EditorChatWindowHandle EditorChatWindows::Register(StringView windowId) {
        const uint64_t token = _nextToken++;
        _ids.emplace_back(windowId);
        _tokens.push_back(token);
        return EditorChatWindowHandle(token);
    }

    void EditorChatWindows::Unregister(uint64_t token) {
        for (size_t i = 0; i < _tokens.size(); ++i) {
            if (_tokens[i] == token) {
                _ids.erase(_ids.begin() + static_cast<std::ptrdiff_t>(i));
                _tokens.erase(_tokens.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
        }
    }

}  // namespace BECore
