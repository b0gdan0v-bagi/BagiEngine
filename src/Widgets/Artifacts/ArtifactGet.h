#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/ArtifactJob.h>
#include <cstdint>
#include <expected>

namespace BECore {

    struct ArtifactGetRequest {
        PoolString kind;
        /// The project the artifact is filed under
        String project;
        /// Absolute; it must not exist and its parent must: the program makes it
        Path into;
        /// Absent: the newest one
        Optional<int64_t> build;
    };

    /// Brings one artifact to this computer
    class ArtifactGet final : public ArtifactJob {
    public:
        /// The error of a download that a Cancel stopped
        static constexpr StringView kCancelled = "The download was cancelled";

        explicit ArtifactGet(UniquePtr<IBagiCiRunner> runner = MakeBagiCiRunner()) : ArtifactJob(std::move(runner)) {}

        /// Has @p program (GetBagiCi) get what @p request names. The error says why nothing started
        [[nodiscard]] std::expected<void, String> Start(const Optional<String>& program, const ArtifactGetRequest& request);

        /// The end of the download, answered once; nothing while it runs and when none does. A success means that something is at `into`, also
        /// after a Cancel that came too late (IsCancelAsked)
        [[nodiscard]] Optional<std::expected<BagiCiFetched, String>> Poll();

    private:
        Path _into;
    };

}  // namespace BECore
