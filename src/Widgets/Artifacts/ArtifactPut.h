#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/ArtifactJob.h>
#include <expected>

namespace BECore {

    /// Sends one file or folder as an artifact
    class ArtifactPut final : public ArtifactJob {
    public:
        /// The error of a send that a Cancel stopped
        static constexpr StringView kCancelled = "The send was cancelled";

        explicit ArtifactPut(UniquePtr<IBagiCiRunner> runner = MakeBagiCiRunner()) : ArtifactJob(std::move(runner)) {}

        /**
         * @brief Has @p program (GetBagiCi) send the one path of @p request, which is absolute
         *
         * The note goes as BuildBagiCiNote makes it. The error says why nothing started.
         */
        [[nodiscard]] std::expected<void, String> Start(const Optional<String>& program, BagiCiPutRequest request);

        /// The end of the send, answered once; nothing while it runs and when none does. What the server holds is a success also after a
        /// Cancel, which came too late then
        [[nodiscard]] Optional<std::expected<BagiCiSent, String>> Poll();
    };

}  // namespace BECore
