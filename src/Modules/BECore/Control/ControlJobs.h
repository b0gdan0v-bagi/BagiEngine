#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace BECore {

    CORE_ENUM(ControlJobState, uint8_t, Running, Succeeded, Failed, Cancelled)

    /// The last lines of a job a finished job keeps for a late status
    inline constexpr size_t kMaxJobKeptLines = 200;

    /// The finished jobs kept for a late status; the one that ended longest ago is dropped first
    inline constexpr size_t kMaxFinishedJobs = 32;

    /// The longest `job_status` waits for its job, in seconds: below the MCP server's call timeout, so an agent that polls with it never meets that timeout
    inline constexpr double kMaxJobWaitSeconds = 30.0;

    /// A line, a status text or an error of a job is cut here between two UTF-8 characters
    inline constexpr size_t kMaxJobLineBytes = 1024;

    /// One line of what a job prints. Tool output: never interned, never a format string
    struct ControlJobLine {
        String text;
        String kind;  ///< empty for a plain line, else `step`, `warning` or `error`
    };

    /// What a kind says about its operation now
    struct ControlJobReading {
        ControlJobState state = ControlJobState::Running;
        Optional<float> fraction;  ///< 0 to 1; none when how far it got is unknown
        String text;               ///< one status line
        String error;              ///< why it failed
        String result;             ///< compact JSON text of the outcome, empty for none

        void Clear() {
            state = ControlJobState::Running;
            fraction.reset();
            text.clear();
            error.clear();
            result.clear();
        }
    };

    /// The window of lines a kind keeps, as absolute numbers counted from 0 for ever: `oldest` is the first it still has, `next` one past the newest
    struct ControlJobLineWindow {
        uint64_t oldest = 0;
        uint64_t next = 0;
    };

    /**
     * @brief What a panel model implements to let an agent follow one kind of long operation (an export, a generate run).
     *
     * A kind is a view over the model's own state: the operation is the panel's, a job only reads it and asks it to cancel. Every call is on the main thread. The model must
     * answer from its own truth even while its panel is closed.
     */
    class IControlJobKind {
    public:
        virtual ~IControlJobKind() = default;

        /// A serial that moves each time a new operation starts and never goes back (an operation id, a counter)
        [[nodiscard]] virtual uint64_t GetOperation() const = 0;

        /// Whether the operation of GetOperation() has not ended
        [[nodiscard]] virtual bool IsRunning() const = 0;

        /// Fills @p reading (cleared by the caller): the state is Running until the operation ended, then its outcome
        virtual void Read(ControlJobReading& reading) = 0;

        /// Appends at most @p max lines to @p out, those with a number from @p from on (from the oldest it still has when @p from is older); a kind with no lines appends none
        virtual ControlJobLineWindow ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) = 0;

        /// The panel's own cancel path; the operation may need frames to end, so the state moves later
        virtual void Cancel() = 0;
    };

    class ControlJobs;

    /// Lets a handle outlive the registry it came from (a model that is destroyed after the service)
    class ControlJobsLink : public RefCountedNonAtomic {
    public:
        ControlJobs* jobs = nullptr;
    };

    /// The registration of a kind; the kind is taken away when the handle ends, and its running jobs end `cancelled`. Move-only, kept as a member of the model
    class ControlJobKindHandle {
    public:
        ControlJobKindHandle() = default;
        ~ControlJobKindHandle();

        ControlJobKindHandle(const ControlJobKindHandle&) = delete;
        ControlJobKindHandle& operator=(const ControlJobKindHandle&) = delete;
        ControlJobKindHandle(ControlJobKindHandle&& other) noexcept;
        ControlJobKindHandle& operator=(ControlJobKindHandle&& other) noexcept;

        /// Takes the kind away now; nothing for an empty handle
        void Reset();

    private:
        friend class ControlJobs;
        ControlJobKindHandle(IntrusivePtr<ControlJobsLink> link, uint64_t token) : _link(std::move(link)), _token(token) {}

        IntrusivePtr<ControlJobsLink> _link;
        uint64_t _token = 0;
    };

    /// One followed operation. Texts are tool output: never interned, never a format string
    class ControlJob {
    public:
        [[nodiscard]] const String& GetId() const {
            return _id;
        }

        [[nodiscard]] const String& GetKind() const {
            return _kindName;
        }

        /// Who started it, null for the engine's own call
        [[nodiscard]] ControlClient* GetClient() const {
            return _client.Get();
        }

        /// GetClient() as the log and the answers name it, the engine's own call included
        [[nodiscard]] String GetStarterName() const;

        [[nodiscard]] ControlJobState GetState() const {
            return _reading.state;
        }

        [[nodiscard]] bool IsRunning() const {
            return _reading.state == ControlJobState::Running;
        }

        /// The last reading, the final one once the job ended
        [[nodiscard]] const ControlJobReading& GetReading() const {
            return _reading;
        }

        /// The kept tail of the lines; line `GetFirstLine() + i` is `GetLines()[i]`
        [[nodiscard]] const Vector<ControlJobLine>& GetLines() const {
            return _lines;
        }

        [[nodiscard]] uint64_t GetFirstLine() const {
            return _firstLine;
        }

        /// One past the newest line read: the cursor of the next status
        [[nodiscard]] uint64_t GetNextLine() const {
            return _nextLine;
        }

        /// Seconds from the start to now, or to the end of a finished job
        [[nodiscard]] double GetElapsedSeconds() const;

    private:
        friend class ControlJobs;

        String _id;
        String _kindName;
        uint64_t _kindToken = 0;
        uint64_t _operation = 0;
        IntrusivePtr<ControlClient> _client;
        ControlJobReading _reading;
        Vector<ControlJobLine> _lines;
        uint64_t _firstLine = 0;
        uint64_t _nextLine = 0;
        bool _cancelAsked = false;
        uint64_t _endSerial = 0;  // 0 while running; counts the ends
        std::chrono::steady_clock::time_point _started;
        std::chrono::steady_clock::time_point _ended;
    };

    /**
     * @brief The long operations an agent follows: kinds that panel models register, and the jobs made for the operations a control call started.
     *
     * Main thread only (`ControlService::Jobs()`). A job is made by Adopt() for an operation the call itself started, never for one the person started, and reads the kind's
     * state at every Poll() (the service polls at the end of each frame). It ends when the kind says it is no longer running, when another operation took the
     * kind's place (`failed`: replaced by another run) or when the kind went away (`cancelled`). The final reading and the last lines stay for a late status.
     */
    class ControlJobs {
    public:
        ControlJobs();
        ~ControlJobs();

        ControlJobs(const ControlJobs&) = delete;
        ControlJobs& operator=(const ControlJobs&) = delete;

        /// @p kind must outlive the handle. A name registered again replaces the earlier kind (its running jobs end `cancelled`)
        [[nodiscard]] ControlJobKindHandle RegisterKind(StringView name, IControlJobKind& kind);

        /// The operation serial of the kind, none when no kind has this name: what a call keeps before it starts the operation
        [[nodiscard]] Optional<uint64_t> GetOperation(StringView kindName) const;

        /**
         * @brief The id of the job of the operation the kind runs now, made when it is not there yet, provided the operation is one that started after @p operationBefore.
         *
         * Nothing when no kind has this name or the serial did not move (the panel refused to start, or the person's operation is the one running).
         * One operation has one job, whoever asks. @p client is who started it.
         */
        [[nodiscard]] Optional<String> Adopt(StringView kindName, IntrusivePtr<ControlClient> client, uint64_t operationBefore);

        [[nodiscard]] const ControlJob* Find(StringView id) const;

        /// The running jobs, newest first, then the finished, the one that ended last first. Valid until the next call that starts, polls or drops a job
        [[nodiscard]] Vector<const ControlJob*> List() const;

        /// Whether any job has not ended, as of the last read. Allocates nothing
        [[nodiscard]] bool HasRunningJob() const;

        /// Reads every running job; the service calls it at the end of each frame
        void Poll();

        /// Asks the kind of a running job to cancel, once however often it is called, and reads the job. A job that ended is left as it is. None for an unknown id
        Optional<ControlJobState> Cancel(StringView id);

    private:
        friend class ControlJobKindHandle;

        struct KindEntry {
            uint64_t token = 0;
            String name;
            IControlJobKind* kind = nullptr;
        };

        void Unregister(uint64_t token);
        [[nodiscard]] KindEntry* FindKind(StringView name);
        [[nodiscard]] KindEntry* FindKindByToken(uint64_t token);
        void PollJob(ControlJob& job);
        void ReadLines(ControlJob& job, IControlJobKind& kind);
        void End(ControlJob& job, ControlJobState state, StringView error);
        void DropOldFinished();

        IntrusivePtr<ControlJobsLink> _link;
        Vector<KindEntry> _kinds;
        Vector<UniquePtr<ControlJob>> _jobs;  // in the order they started
        Vector<ControlJobLine> _chunk;        // the lines of one read, kept for its capacity
        uint64_t _nextToken = 1;
        uint64_t _serial = 0;     // the number in the next id
        uint64_t _endSerial = 0;  // the ends so far
    };

}  // namespace BECore
