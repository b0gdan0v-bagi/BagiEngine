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
            EditorChatWindows::GetInstance().Unregister(_token);
            _token = 0;
        }
    }

    EditorChatWindowHandle EditorChatWindows::Register(StringView windowId) {
        const uint64_t token = _nextToken++;
        _ids.emplace_back(windowId);
        _tokens.push_back(token);
        return EditorChatWindowHandle(token);
    }

    EditorChatWindowHandle EditorChatWindows::RegisterSource() {
        const uint64_t token = _nextToken++;
        _sources.push_back(token);
        return EditorChatWindowHandle(token);
    }

    void EditorChatWindows::Unregister(uint64_t token) {
        if (const auto source = eastl::find(_sources.begin(), _sources.end(), token); source != _sources.end()) {
            _sources.erase(source);
            return;
        }
        for (size_t i = 0; i < _tokens.size(); ++i) {
            if (_tokens[i] == token) {
                _ids.erase(_ids.begin() + static_cast<std::ptrdiff_t>(i));
                _tokens.erase(_tokens.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
        }
    }

}  // namespace BECore
