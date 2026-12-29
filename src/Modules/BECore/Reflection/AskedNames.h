#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/LinearArena.h>
#include <BECore/Types/Containers.h>
#include <cstring>

namespace BECore {

    /// The chunk of the arena behind the lists: a scope keeps a few names and its reader gives them back at the scope's end, so a small one is enough
    inline constexpr size_t kAskedNamesArenaChunkBytes = 4 * 1024;

    /**
     * @brief The names a reader was asked for in one scope, each once, in an arena the reader owns and rewinds
     *
     * Destroying the list frees nothing: it must be gone before the arena is rewound past it.
     */
    class AskedNames {
    public:
        /// Takes nothing from @p arena until the first name
        explicit AskedNames(LinearArena& arena) : _names(ArenaAllocator(arena)) {}

        bool Contains(StringView name) const {
            for (const StringView known : _names) {
                if (known == name) {
                    return true;
                }
            }
            return false;
        }

        /// The text is copied into the arena, because a caller's name may be a temporary
        void Add(StringView name) {
            if (Contains(name)) {
                return;
            }
            Reserve();
            char* const text = _names.get_allocator().GetArena().Allocate<char>(name.size());
            std::memcpy(text, name.data(), name.size());
            _names.push_back(StringView(text, name.size()));
        }

        /// Keeps the view itself: its text must outlive the list
        void AddBorrowed(StringView name) {
            if (Contains(name)) {
                return;
            }
            Reserve();
            _names.push_back(name);
        }

        const ArenaVector<StringView>& View() const {
            return _names;
        }

    private:
        /// Reserved at once because an arena vector leaves its old blocks behind when it grows
        void Reserve() {
            constexpr size_t kExpectedAskedNames = 16;
            if (_names.capacity() == 0) {
                _names.reserve(kExpectedAskedNames);
            }
        }

        ArenaVector<StringView> _names;
    };

}  // namespace BECore
