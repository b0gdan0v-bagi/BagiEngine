#pragma once

#ifndef _WIN32

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <fcntl.h>
#include <unistd.h>

namespace BECore::Tests {

    /// An anonymous pipe the file layer can open by path: it takes written bytes and refuses a disk sync, which tells File::Flush from
    /// File::Sync. Declare it before the File that writes into it: a write after the read end is closed raises SIGPIPE
    class ScopedPipe {
    public:
        ScopedPipe() {
            // A read of an empty pipe returns at once, so a case whose bytes never arrived fails instead of hanging
            _open = pipe(_ends) == 0 && fcntl(_ends[0], F_SETFL, O_NONBLOCK) == 0;
        }
        ~ScopedPipe() {
            for (const int end : _ends) {
                if (end >= 0) {
                    close(end);
                }
            }
        }
        ScopedPipe(const ScopedPipe&) = delete;
        ScopedPipe& operator=(const ScopedPipe&) = delete;

        [[nodiscard]] bool IsOpen() const noexcept {
            return _open;
        }

        [[nodiscard]] String WritePath() const {
            return Format("/dev/fd/{}", _ends[1]);
        }

        /// The bytes waiting in the pipe, as far as one small read takes them; empty when none arrived
        [[nodiscard]] String ReadAvailable() {
            char bytes[64];
            const ssize_t count = read(_ends[0], bytes, sizeof(bytes));
            return count > 0 ? String(bytes, static_cast<size_t>(count)) : String{};
        }

    private:
        int _ends[2] = {-1, -1};  ///< read, write
        bool _open = false;
    };

}  // namespace BECore::Tests

#endif
