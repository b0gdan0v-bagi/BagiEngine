#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/ArtifactJob.h>
#include <expected>

namespace BECore {

    struct ArtifactListRequest {
        PoolString kind;
        /// Only what is filed under this project; empty: under any
        String project;
    };

    /// Lists what was sent of one kind
    class ArtifactList final : public ArtifactJob {
    public:
        explicit ArtifactList(UniquePtr<IBagiCiRunner> runner = MakeBagiCiRunner()) : ArtifactJob(std::move(runner)) {}

        /// Asks @p program (GetBagiCi). The error says why nothing started
        [[nodiscard]] std::expected<void, String> Start(const Optional<String>& program, const ArtifactListRequest& request);

        /// The end of the list, answered once; nothing while it runs and when none does
        [[nodiscard]] Optional<std::expected<BagiCiList, String>> Poll();
    };

}  // namespace BECore
