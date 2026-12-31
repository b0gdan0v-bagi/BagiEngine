#include "ArtifactPut.h"

#include <BECore/File/Path.h>

namespace BECore {

    std::expected<void, String> ArtifactPut::Start(const Optional<String>& program, BagiCiPutRequest request) {
        if (auto checked = CheckStart(program, request.kind); !checked) {
            return checked;
        }
        // The answer is read as that of one item
        if (request.paths.size() != 1) {
            return std::unexpected(String("A send takes one path"));
        }
        if (!PathIsAbsolute(request.paths.front())) {
            return std::unexpected(Format("'{}' is not an absolute path", request.paths.front()));
        }
        if (request.note) {
            request.note = BuildBagiCiNote(*request.note, std::nullopt);
        }
        return Run(BuildBagiCiPut(*program, request));
    }

    Optional<std::expected<BagiCiSent, String>> ArtifactPut::Poll() {
        const Optional<BagiCiAnswer> answer = TakeAnswer();
        if (!answer) {
            return std::nullopt;
        }
        auto sent = ReadBagiCiPut(*answer);
        if (!sent && IsCancelAsked()) {
            return std::unexpected(String(kCancelled));
        }
        return sent;
    }

}  // namespace BECore
