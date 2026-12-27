#include <BECore/Telemetry/TelemetryCrashPlatform.h>
#include <SDL3/SDL_platform_defines.h>

#if !defined(SDL_PLATFORM_WINDOWS)

#if defined(SDL_PLATFORM_EMSCRIPTEN)

namespace BECore::Detail {

    // No signal reaches a page: its crashes are the business of the page's shell
    CrashFile::CrashFile(size_t) : _handle(-1) {}
    CrashFile::~CrashFile() = default;

    bool CrashFile::IsOpen() const {
        return _handle >= 0;
    }

    void CrashFile::Write(StringView) {}
    void CrashFile::WriteStack() {}

    bool PrepareCrashPath(size_t, StringView) {
        return false;
    }

    bool InstallCrashHooks() {
        return false;
    }

    void RemoveCrashHooks() {}

    String DescribeCrashImage() {
        return {};
    }

}  // namespace BECore::Detail

#else

#include <cerrno>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

// Android has no execinfo at the API levels the engine builds for
#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)
#define BE_CRASH_STACK 1
#include <execinfo.h>
#else
#define BE_CRASH_STACK 0
#endif

#if defined(SDL_PLATFORM_APPLE)
#include <dlfcn.h>
#include <mach-o/loader.h>
#else
#include <link.h>
#endif

namespace BECore::Detail {

    namespace {

        struct CrashSignal {
            int number;
            StringView name;
            bool fault;  ///< raised by an instruction, which raises it again when the handler returns
        };

        constexpr Array<CrashSignal, 6> kSignals = {{
            {SIGSEGV, "SIGSEGV", true},
            {SIGABRT, "SIGABRT", false},
            {SIGBUS, "SIGBUS", true},
            {SIGILL, "SIGILL", true},
            {SIGFPE, "SIGFPE", true},
            {SIGTRAP, "SIGTRAP", false},
        }};

        /// A larger si_code says a process sent the signal (macOS), as does one that is not positive (Linux)
        constexpr int kFirstSenderCode = 0x10000;
        constexpr size_t kMaxPathBytes = 1024;
        constexpr size_t kStackFrames = 64;
        constexpr size_t kAltStackBytes = 128 * 1024;
        constexpr mode_t kReportMode = 0600;
        /// How long a second crashing thread waits for the first one's report before it takes the process down
        constexpr long kWaitStepNanoseconds = 10'000'000;
        constexpr int kWaitSteps = 200;

        // Process state: a signal handler gets no context of its own
        char g_paths[kTelemetryCrashReports][kMaxPathBytes];
        struct sigaction g_previous[kSignals.size()];
        alignas(16) char g_altStack[kAltStackBytes];
        bool g_ownsAltStack = false;
        std::atomic<bool> g_reporting{false};
        std::atomic<bool> g_reported{false};

        void OnSignal(int number, siginfo_t* info, void*) {
            size_t position = 0;
            while (position + 1 < kSignals.size() && kSignals[position].number != number) {
                ++position;
            }
            const CrashSignal& crash = kSignals[position];
            if (!g_reporting.exchange(true)) {
                WriteCrashReport(0, "signal", crash.name);
                g_reported.store(true);
            } else {
                for (int step = 0; step < kWaitSteps && !g_reported.load(); ++step) {
                    const timespec pause{0, kWaitStepNanoseconds};
                    ::nanosleep(&pause, nullptr);
                }
            }
            sigaction(number, &g_previous[position], nullptr);
            // A fault comes again by itself, so the previous action sees it as it happened; anything else has to be sent again
            if (!(crash.fault && info != nullptr && info->si_code > 0 && info->si_code < kFirstSenderCode)) {
                raise(number);
            }
        }

        /// The alternate stack is the calling thread's, so a stack overflow is reported for that thread alone. A stack somebody set stays
        void SetAltStack() {
            stack_t current{};
            if (sigaltstack(nullptr, &current) != 0 || (current.ss_flags & SS_DISABLE) == 0) {
                return;
            }
            stack_t ours{};
            ours.ss_sp = g_altStack;
            ours.ss_size = kAltStackBytes;
            g_ownsAltStack = sigaltstack(&ours, nullptr) == 0;
        }

        void RemoveAltStack() {
            stack_t current{};
            if (!g_ownsAltStack || sigaltstack(nullptr, &current) != 0 || current.ss_sp != g_altStack) {
                return;
            }
            stack_t none{};
            none.ss_flags = SS_DISABLE;
            none.ss_size = kAltStackBytes;
            sigaltstack(&none, nullptr);
            g_ownsAltStack = false;
        }

#if !defined(SDL_PLATFORM_APPLE)
        struct ImageSearch {
            uintptr_t address = 0;
            String text;
        };

        /// The build identifier of the image's GNU note; empty when it was linked without one
        String BuildIdOf(const dl_phdr_info& info) {
            constexpr size_t kNoteAlignment = 4;
            constexpr StringView kOwner = "GNU";
            const auto aligned = [](size_t size) { return (size + kNoteAlignment - 1) & ~(kNoteAlignment - 1); };
            for (int i = 0; i < info.dlpi_phnum; ++i) {
                if (info.dlpi_phdr[i].p_type != PT_NOTE) {
                    continue;
                }
                const char* note = reinterpret_cast<const char*>(info.dlpi_addr + info.dlpi_phdr[i].p_vaddr);
                const char* const end = note + info.dlpi_phdr[i].p_memsz;
                while (note + sizeof(ElfW(Nhdr)) <= end) {
                    const auto& header = *reinterpret_cast<const ElfW(Nhdr)*>(note);
                    const char* const name = note + sizeof(ElfW(Nhdr));
                    const auto* const value = reinterpret_cast<const uint8_t*>(name + aligned(header.n_namesz));
                    if (header.n_type == NT_GNU_BUILD_ID && header.n_namesz == kOwner.size() + 1 && StringView(name, kOwner.size()) == kOwner) {
                        String id;
                        for (size_t byte = 0; byte < header.n_descsz; ++byte) {
                            AppendFormat(id, "{:02x}", value[byte]);
                        }
                        return id;
                    }
                    note = reinterpret_cast<const char*>(value) + aligned(header.n_descsz);
                }
            }
            return {};
        }

        int FindImage(dl_phdr_info* info, size_t, void* context) {
            ImageSearch& search = *static_cast<ImageSearch*>(context);
            for (int i = 0; i < info->dlpi_phnum; ++i) {
                const auto& segment = info->dlpi_phdr[i];
                const uintptr_t start = info->dlpi_addr + segment.p_vaddr;
                if (segment.p_type == PT_LOAD && search.address >= start && search.address < start + segment.p_memsz) {
                    search.text = Format("0x{:x} {}", static_cast<uint64_t>(info->dlpi_addr), BuildIdOf(*info));
                    return 1;
                }
            }
            return 0;
        }
#endif

    }  // namespace

    CrashFile::CrashFile(size_t slot) : _handle(::open(g_paths[slot], O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, kReportMode)) {}

    CrashFile::~CrashFile() {
        if (IsOpen()) {
            ::close(static_cast<int>(_handle));
        }
    }

    bool CrashFile::IsOpen() const {
        return _handle >= 0;
    }

    void CrashFile::Write(StringView text) {
        while (IsOpen() && !text.empty()) {
            const ssize_t written = ::write(static_cast<int>(_handle), text.data(), text.size());
            if (written > 0) {
                text.remove_prefix(static_cast<size_t>(written));
            } else if (errno != EINTR) {
                return;
            }
        }
    }

    void CrashFile::WriteStack() {
#if BE_CRASH_STACK
        void* frames[kStackFrames];
        const int count = backtrace(frames, static_cast<int>(kStackFrames));
        backtrace_symbols_fd(frames, count, static_cast<int>(_handle));
#endif
    }

    bool PrepareCrashPath(size_t slot, StringView path) {
        if (path.size() >= kMaxPathBytes) {
            return false;
        }
        path.copy(g_paths[slot], path.size());
        g_paths[slot][path.size()] = '\0';
        return true;
    }

    bool InstallCrashHooks() {
#if BE_CRASH_STACK
        // The first call may load a library, which a handler must not do
        void* frame = nullptr;
        backtrace(&frame, 1);
#endif
        SetAltStack();
        g_reporting.store(false);
        g_reported.store(false);
        struct sigaction action{};
        action.sa_sigaction = &OnSignal;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&action.sa_mask);
        for (size_t i = 0; i < kSignals.size(); ++i) {
            sigaction(kSignals[i].number, &action, &g_previous[i]);
        }
        return true;
    }

    void RemoveCrashHooks() {
        for (size_t i = 0; i < kSignals.size(); ++i) {
            struct sigaction current{};
            if (sigaction(kSignals[i].number, nullptr, &current) == 0 && (current.sa_flags & SA_SIGINFO) != 0 && current.sa_sigaction == &OnSignal) {
                sigaction(kSignals[i].number, &g_previous[i], nullptr);
            }
        }
        RemoveAltStack();
    }

    String DescribeCrashImage() {
#if defined(SDL_PLATFORM_APPLE)
        Dl_info info{};
        if (dladdr(reinterpret_cast<const void*>(&DescribeCrashImage), &info) == 0) {
            return {};
        }
        const auto* header = static_cast<const mach_header_64*>(info.dli_fbase);
        String id;
        const auto* command = reinterpret_cast<const load_command*>(header + 1);
        for (uint32_t i = 0; i < header->ncmds; ++i) {
            if (command->cmd == LC_UUID) {
                for (const uint8_t byte : reinterpret_cast<const uuid_command*>(command)->uuid) {
                    AppendFormat(id, "{:02x}", byte);
                }
                break;
            }
            command = reinterpret_cast<const load_command*>(reinterpret_cast<const char*>(command) + command->cmdsize);
        }
        return Format("0x{:x} {}", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(header)), id);
#else
        ImageSearch search{.address = reinterpret_cast<uintptr_t>(&DescribeCrashImage)};
        dl_iterate_phdr(&FindImage, &search);
        return search.text;
#endif
    }

}  // namespace BECore::Detail

#endif

#endif
