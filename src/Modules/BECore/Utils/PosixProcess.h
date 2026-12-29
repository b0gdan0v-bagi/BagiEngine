#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_platform_defines.h>

// The web and Android start no program. iOS has no `ChildProcess` either, but the terminal's test for Apple takes it in
#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_EMSCRIPTEN) && !defined(SDL_PLATFORM_ANDROID)

#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

/// What the POSIX starters of programs hold. Private to them
namespace BECore::PosixProcess {

    /// Descriptors looked at for one a program must not inherit
    inline constexpr int kScannedDescriptors = 4096;

    /// A file descriptor closed with its owner
    class Descriptor {
    public:
        Descriptor() = default;
        Descriptor(const Descriptor&) = delete;
        Descriptor& operator=(const Descriptor&) = delete;
        ~Descriptor() {
            Close();
        }

        void Reset(int descriptor) {
            Close();
            _descriptor = descriptor;
        }
        [[nodiscard]] int Release() {
            const int descriptor = _descriptor;
            _descriptor = -1;
            return descriptor;
        }
        void Close() {
            if (_descriptor >= 0) {
                ::close(_descriptor);
                _descriptor = -1;
            }
        }
        [[nodiscard]] int Get() const {
            return _descriptor;
        }

    private:
        int _descriptor = -1;
    };

    /// The null-terminated `argv` or `envp` over @p texts, which must outlive it
    [[nodiscard]] inline Vector<char*> ArgumentPointers(const Vector<String>& texts) {
        Vector<char*> pointers;
        pointers.reserve(texts.size() + 1);
        for (const String& text : texts) {
            // exec and posix_spawn read the strings and never write them
            pointers.push_back(const_cast<char*>(text.c_str()));
        }
        pointers.push_back(nullptr);
        return pointers;
    }

    /// Descriptors past the standard streams without close-on-exec, which a program would inherit. Asked before a fork, because the child may
    /// only call async-signal-safe functions
    [[nodiscard]] inline Vector<int> InheritableDescriptors() {
        Vector<int> found;
        const int limit = std::min<int>(::getdtablesize(), kScannedDescriptors);
        for (int descriptor = STDERR_FILENO + 1; descriptor < limit; ++descriptor) {
            if (const int flags = ::fcntl(descriptor, F_GETFD); flags >= 0 && (flags & FD_CLOEXEC) == 0) {
                found.push_back(descriptor);
            }
        }
        return found;
    }

}  // namespace BECore::PosixProcess

#endif
