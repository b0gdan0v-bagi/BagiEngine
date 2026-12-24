#include <BECore/Utils/ChildProcessPipes.h>
#include <SDL3/SDL_platform_defines.h>

#if !defined(SDL_PLATFORM_WINDOWS)

#if defined(SDL_PLATFORM_EMSCRIPTEN) || defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)

namespace BECore::Detail {

    std::expected<UniquePtr<IChildPipes>, String> SpawnChild(const Vector<String>& arguments, const String&, const Vector<String>&) {
        return std::unexpected(Format("cannot run {}: this platform has no processes", arguments.front()));
    }

    bool IsRunnableFile(const String&) {
        return false;
    }

}  // namespace BECore::Detail

#else

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(SDL_PLATFORM_APPLE)
#include <Availability.h>
#endif

namespace BECore::Detail {

    namespace {

        constexpr size_t kReadChunkBytes = 16 * 1024;
        /// Chunks of one output taken in one call, so a program that writes without a pause does not keep the reader inside
        constexpr uint32_t kMaxChunksPerRead = 64;
        constexpr int kReadEnd = 0;
        constexpr int kWriteEnd = 1;
        /// The exit code when the end of the program could not be read
        constexpr int kLostExitCode = -1;
#if !defined(SDL_PLATFORM_APPLE)
        /// Descriptors looked at for one the program must not inherit
        constexpr int kScannedDescriptors = 1024;
#endif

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

        /// Both ends close in any other program this process starts, which would else keep the pipe open past the child
        bool OpenPipe(Descriptor& readEnd, Descriptor& writeEnd) {
            int ends[2] = {-1, -1};
            if (::pipe(ends) != 0) {
                return false;
            }
            ::fcntl(ends[kReadEnd], F_SETFD, FD_CLOEXEC);
            ::fcntl(ends[kWriteEnd], F_SETFD, FD_CLOEXEC);
            ::fcntl(ends[kReadEnd], F_SETFL, O_NONBLOCK);
            readEnd.Reset(ends[kReadEnd]);
            writeEnd.Reset(ends[kWriteEnd]);
            return true;
        }

        void Drain(Descriptor& pipe, String& text) {
            char chunk[kReadChunkBytes];
            for (uint32_t i = 0; i < kMaxChunksPerRead && pipe.Get() >= 0; ++i) {
                const ssize_t count = ::read(pipe.Get(), chunk, sizeof(chunk));
                if (count > 0) {
                    text.append(chunk, static_cast<size_t>(count));
                } else if (count < 0 && errno == EINTR) {
                    continue;
                } else {
                    if (count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                        pipe.Close();
                    }
                    return;
                }
            }
        }

        class PosixChildPipes final : public IChildPipes {
        public:
            /// The read ends are filled before the start, the process id after it
            Descriptor output;
            Descriptor errors;
            pid_t process = -1;

            void Read(String& outputText, String& errorText, bool takeOutput, uint32_t waitMs) override {
                // A negative descriptor is skipped by poll, which then only waits
                pollfd watched[2] = {{takeOutput ? output.Get() : -1, POLLIN, 0}, {errors.Get(), POLLIN, 0}};
                ::poll(watched, 2, static_cast<int>(waitMs));
                if (takeOutput) {
                    Drain(output, outputText);
                }
                Drain(errors, errorText);
            }

            Optional<int> Exited() override {
                if (_exitCode) {
                    return _exitCode;
                }
                int status = 0;
                const pid_t done = ::waitpid(process, &status, WNOHANG);
                if (done == process) {
                    _exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
                } else if (done < 0 && errno != EINTR) {
                    _exitCode = kLostExitCode;
                }
                return _exitCode;
            }

            void Signal(ChildSignal signal) override {
                // The program before its group: a shell that sees what it started die before its own turn exits with a code of its own.
                // Only while unreaped, as its process id may name another program afterwards
                if (signal == ChildSignal::Kill && !_exitCode) {
                    ::kill(process, SIGKILL);
                }
                // The group of the program; with no member left the call fails and nothing is meant to happen
                ::kill(-process, signal == ChildSignal::Kill ? SIGKILL : SIGTERM);
            }

        private:
            Optional<int> _exitCode;
        };

        void AddWorkingDirectory(posix_spawn_file_actions_t& actions, const String& folder) {
#if defined(SDL_PLATFORM_APPLE) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 260000
            posix_spawn_file_actions_addchdir(&actions, folder.c_str());
#else
            posix_spawn_file_actions_addchdir_np(&actions, folder.c_str());
#endif
        }

        Vector<char*> Pointers(const Vector<String>& texts) {
            Vector<char*> pointers;
            pointers.reserve(texts.size() + 1);
            for (const String& text : texts) {
                // posix_spawn reads the strings and never writes them
                pointers.push_back(const_cast<char*>(text.c_str()));
            }
            pointers.push_back(nullptr);
            return pointers;
        }

    }  // namespace

    std::expected<UniquePtr<IChildPipes>, String> SpawnChild(const Vector<String>& arguments, const String& workingDirectory, const Vector<String>& environment) {
        const String& program = arguments.front();
        auto pipes = MakeUnique<PosixChildPipes>();
        Descriptor outputEnd;
        Descriptor errorEnd;
        if (!OpenPipe(pipes->output, outputEnd) || !OpenPipe(pipes->errors, errorEnd)) {
            return std::unexpected(Format("could not start {}: {}", program, StringView(std::strerror(errno))));
        }

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);

        short flags = POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETPGROUP;
#if defined(SDL_PLATFORM_APPLE)
        // Only the three set below reach the program: it holds no socket or file of the editor open
        flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
        for (int descriptor = STDERR_FILENO + 1; descriptor < kScannedDescriptors; ++descriptor) {
            if (const int set = ::fcntl(descriptor, F_GETFD); set >= 0 && (set & FD_CLOEXEC) == 0) {
                posix_spawn_file_actions_addclose(&actions, descriptor);
            }
        }
#endif
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, outputEnd.Get(), STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&actions, errorEnd.Get(), STDERR_FILENO);
        if (!workingDirectory.empty()) {
            AddWorkingDirectory(actions, workingDirectory);
        }

        // This process may ignore signals that the program counts on (SDL ignores SIGPIPE)
        sigset_t defaults;
        sigemptyset(&defaults);
        for (const int signal : {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD}) {
            sigaddset(&defaults, signal);
        }
        sigset_t mask;
        sigemptyset(&mask);
        posix_spawnattr_setsigdefault(&attributes, &defaults);
        posix_spawnattr_setsigmask(&attributes, &mask);
        posix_spawnattr_setpgroup(&attributes, 0);
        posix_spawnattr_setflags(&attributes, flags);

        const Vector<char*> argumentPointers = Pointers(arguments);
        const Vector<char*> environmentPointers = Pointers(environment);
        const int error = posix_spawnp(&pipes->process, program.c_str(), &actions, &attributes, argumentPointers.data(), environmentPointers.data());
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attributes);
        if (error != 0) {
            return std::unexpected(Format("could not start {}: {}", program, StringView(std::strerror(error))));
        }
        return UniquePtr<IChildPipes>(std::move(pipes));
    }

    bool IsRunnableFile(const String& path) {
        return ::access(path.c_str(), X_OK) == 0;
    }

}  // namespace BECore::Detail

#endif

#endif
