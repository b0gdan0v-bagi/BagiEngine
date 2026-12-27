#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <atomic>

namespace BECore {

    /// Where a ProjectFingerprintJob reads
    CORE_ENUM(FingerprintThread, uint8_t,
              Background,  ///< a thread of its own; the caller's in a single-thread build
              Caller)      ///< inside Start, so that a test waits for nothing

    struct FingerprintTarget {
        Path folder;
        /// The recorded stamp: a folder that still has it is not read. Empty: read whatever the times say
        String stamp;
    };

    struct ProjectFingerprint {
        Path folder;
        /// The folder has the stamp of its target, so no file was read and `files` has no fingerprint
        bool unchanged = false;
        ProjectFiles files;
        /// Why the files could not be told; empty otherwise
        String error;
    };

    /**
     * @brief HashProjectFiles for folders, off the main thread
     *
     * One run at a time, asked for its end by Poll, which allocates nothing while there is none. The destructor cancels and waits.
     */
    class ProjectFingerprintJob {
    public:
        explicit ProjectFingerprintJob(FingerprintThread thread = FingerprintThread::Background) : _where(thread) {}
        ~ProjectFingerprintJob() {
            Cancel();
        }
        ProjectFingerprintJob(const ProjectFingerprintJob&) = delete;
        ProjectFingerprintJob& operator=(const ProjectFingerprintJob&) = delete;

        /// Looks at @p targets; a run that was not polled to its end is cancelled first
        void Start(Vector<FingerprintTarget> targets);

        /// The answers of the run, one per target in their order, once; nothing while it goes on and when none was started
        [[nodiscard]] Optional<Vector<ProjectFingerprint>> Poll();

        /// Ends the run and drops its answers
        void Cancel();

        /// From Start to the Poll that answers, or to Cancel
        [[nodiscard]] bool IsRunning() const {
            return _running;
        }

    private:
        /// The body of the run: the only code that touches _targets and _results until _done
        void Run();
        void Join();

        Vector<FingerprintTarget> _targets;
        Vector<ProjectFingerprint> _results;
        std::atomic<bool> _cancel{false};
        std::atomic<bool> _done{false};
        Thread _thread;
        FingerprintThread _where;
        bool _running = false;
    };

}  // namespace BECore
