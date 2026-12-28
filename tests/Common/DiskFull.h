#pragma once

#if !defined(_WIN32)

#include <csignal>
#include <cstddef>
#include <cstdio>
#include <sys/resource.h>

namespace BECore::Tests {

    /**
     * @brief While it lives, a write that would take a file past @p fileBytes fails, part of it written, as on a full disk
     *
     * The limit is the whole process's: the scope holds the one call under test, and no assertion, print or other write of the
     * test. The hard limit stays, so the destructor can restore the soft one.
     */
    class DiskFull {
    public:
        explicit DiskFull(size_t fileBytes) {
            static_cast<void>(std::fflush(stdout));
            static_cast<void>(std::fflush(stderr));
            // Ignored, the write answers with an error; by default the signal ends the process
            _previousHandler = std::signal(SIGXFSZ, SIG_IGN);
            getrlimit(RLIMIT_FSIZE, &_previousLimit);
            rlimit lowered = _previousLimit;
            lowered.rlim_cur = static_cast<rlim_t>(fileBytes);
            setrlimit(RLIMIT_FSIZE, &lowered);
        }

        ~DiskFull() {
            setrlimit(RLIMIT_FSIZE, &_previousLimit);
            std::signal(SIGXFSZ, _previousHandler);
        }

        DiskFull(const DiskFull&) = delete;
        DiskFull& operator=(const DiskFull&) = delete;

    private:
        rlimit _previousLimit{};
        void (*_previousHandler)(int) = SIG_DFL;
    };

}  // namespace BECore::Tests

#endif
