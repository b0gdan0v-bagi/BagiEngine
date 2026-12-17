#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

namespace BECore {

    class EditorChatWindows;

    /// The registration of a chat window; it ends with the handle. Move-only
    class EditorChatWindowHandle {
    public:
        EditorChatWindowHandle() = default;
        ~EditorChatWindowHandle();

        EditorChatWindowHandle(const EditorChatWindowHandle&) = delete;
        EditorChatWindowHandle& operator=(const EditorChatWindowHandle&) = delete;
        EditorChatWindowHandle(EditorChatWindowHandle&& other) noexcept;
        EditorChatWindowHandle& operator=(EditorChatWindowHandle&& other) noexcept;

        /// Unregisters now (a no-op for an empty handle)
        void Reset();

    private:
        friend class EditorChatWindows;
        explicit EditorChatWindowHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /**
     * @brief The chat windows that are alive, by the ImGui id each is docked by, for the Chat workspace's layout
     *
     * A chat window is made and closed at run time and has no open flag a workspace could store, so it is no entry of EditorPanelRegistry. The id is the part
     * that never changes, `###chat<id>` with no title: ImGui hashes only what follows `###`, so `Title###chat<id>` is the same window. Main thread only, so it
     * takes no lock.
     */
    class EditorChatWindows : public Singleton<EditorChatWindows> {
    public:
        EditorChatWindows() = default;

        /// Lists @p windowId until the handle ends
        [[nodiscard]] EditorChatWindowHandle Register(StringView windowId);

        /// The registered ids in the order they were made; valid until one is added or removed
        [[nodiscard]] Span<const String> GetIds() const {
            return {_ids.data(), _ids.size()};
        }

    private:
        friend class EditorChatWindowHandle;

        void Unregister(uint64_t token);

        Vector<String> _ids;
        Vector<uint64_t> _tokens;  // parallel to _ids
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
