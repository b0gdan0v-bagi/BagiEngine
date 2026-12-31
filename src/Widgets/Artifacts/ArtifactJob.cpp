#include "ArtifactJob.h"

namespace BECore {

    void ArtifactJob::Cancel() {
        if (_runner->IsRunning()) {
            _cancelled = true;
            _runner->Cancel();
        }
    }

    std::expected<void, String> ArtifactJob::CheckStart(const Optional<String>& program, PoolString kind) const {
        if (_runner->IsRunning()) {
            return std::unexpected(String("The job is running already"));
        }
        if (!program) {
            return std::unexpected(Format("This computer has no {}", kBagiCiProgram));
        }
        if (!IsBagiCiKind(kind.ToStringView())) {
            return std::unexpected(Format("'{}' is no kind of artifact", kind.ToStringView()));
        }
        return {};
    }

    std::expected<void, String> ArtifactJob::Run(Vector<String> arguments) {
        auto started = _runner->Start(std::move(arguments));
        if (started) {
            _cancelled = false;
        }
        return started;
    }

}  // namespace BECore
