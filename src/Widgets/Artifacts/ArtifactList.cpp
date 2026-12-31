#include "ArtifactList.h"

namespace BECore {

    namespace {

        constexpr StringView kCancelled = "The list was cancelled";

    }  // namespace

    std::expected<void, String> ArtifactList::Start(const Optional<String>& program, const ArtifactListRequest& request) {
        if (auto checked = CheckStart(program, request.kind); !checked) {
            return checked;
        }
        return Run(BuildBagiCiList(*program, request.kind, request.project));
    }

    Optional<std::expected<BagiCiList, String>> ArtifactList::Poll() {
        const Optional<BagiCiAnswer> answer = TakeAnswer();
        if (!answer) {
            return std::nullopt;
        }
        auto list = ReadBagiCiList(*answer);
        if (!list && IsCancelAsked()) {
            return std::unexpected(String(kCancelled));
        }
        return list;
    }

}  // namespace BECore
