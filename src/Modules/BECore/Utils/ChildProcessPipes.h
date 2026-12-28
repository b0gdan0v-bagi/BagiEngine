#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

/// The half of ChildProcess that each platform writes for itself (ChildProcessPosix.cpp, ChildProcessWindows.cpp)
namespace BECore::Detail {

    CORE_ENUM(ChildSignal, uint8_t, Terminate, Kill)

    /// One started program with its two output pipes; destroying it closes the pipes and ends nothing
    class IChildPipes {
    public:
        virtual ~IChildPipes() = default;

        /// Waits at most @p waitMs for output and appends what is there. With @p takeOutput false standard output stays in its pipe, which holds
        /// the program back once the pipe is full
        virtual void Read(String& output, String& errors, bool takeOutput, uint32_t waitMs) = 0;

        /// The exit code once the program has ended, the same from then on. Never waits
        [[nodiscard]] virtual Optional<int> Exited() = 0;

        /// Ends the program and what it started
        virtual void Signal(ChildSignal signal) = 0;
    };

    /// @p environment is the whole environment of the program, as `name=value`
    [[nodiscard]] std::expected<UniquePtr<IChildPipes>, String> SpawnChild(const Vector<String>& arguments, const String& workingDirectory, const Vector<String>& environment);

    /// Whether @p path, a file, may be run
    [[nodiscard]] bool IsRunnableFile(const String& path);

    /// System32 and the Windows folder, in the order the OS looks in them. Windows only
    [[nodiscard]] Vector<String> WindowsSystemFolders();

}  // namespace BECore::Detail
