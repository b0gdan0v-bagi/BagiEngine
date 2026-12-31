#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/BagiCi.h>
#include <Widgets/Artifacts/BagiCiRunner.h>
#include <expected>

namespace BECore {

    /// What the jobs on the program share: one command at a time, its progress and its cancel. Main thread only
    class ArtifactJob {
    public:
        /// How far the running command says it is, as of the last Poll
        [[nodiscard]] BagiCiProgress GetProgress() const {
            return _runner->GetProgress();
        }

        /// Asks the running command to end; Poll still answers its end. Nothing while none runs
        void Cancel();

        [[nodiscard]] bool IsRunning() const {
            return _runner->IsRunning();
        }

        /// Whether Cancel was asked of the command started last: with a success all the same, it came too late
        [[nodiscard]] bool IsCancelAsked() const {
            return _cancelled;
        }

    protected:
        explicit ArtifactJob(UniquePtr<IBagiCiRunner> runner) : _runner(std::move(runner)) {}

        /// Why no job of @p kind may start: a command runs, there is no @p program, or @p kind is no kind
        [[nodiscard]] std::expected<void, String> CheckStart(const Optional<String>& program, PoolString kind) const;

        /// Starts @p arguments, the program first
        [[nodiscard]] std::expected<void, String> Run(Vector<String> arguments);

        [[nodiscard]] Optional<BagiCiAnswer> TakeAnswer() {
            return _runner->Poll();
        }

    private:
        UniquePtr<IBagiCiRunner> _runner;
        bool _cancelled = false;
    };

}  // namespace BECore
