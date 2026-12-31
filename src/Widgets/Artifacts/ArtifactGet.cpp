#include "ArtifactGet.h"

#include <BECore/File/File.h>

namespace BECore {

    std::expected<void, String> ArtifactGet::Start(const Optional<String>& program, const ArtifactGetRequest& request) {
        if (auto checked = CheckStart(program, request.kind); !checked) {
            return checked;
        }
        if (!request.into.IsAbsolute()) {
            return std::unexpected(Format("'{}' is not an absolute path", request.into.View()));
        }
        if (request.project.empty()) {
            return std::unexpected(String("A download takes the name of a project"));
        }
        auto started = Run(BuildBagiCiGet(*program, request.kind, request.into.View(), request.build, request.project));
        if (started) {
            _into = request.into;
        }
        return started;
    }

    Optional<std::expected<BagiCiFetched, String>> ArtifactGet::Poll() {
        const Optional<BagiCiAnswer> answer = TakeAnswer();
        if (!answer) {
            return std::nullopt;
        }
        auto fetched = ReadBagiCiFetched(*answer);
        if (fetched && !GetFileInfo(_into.View())) {
            fetched = std::unexpected(Format("{} left nothing at '{}'", kBagiCiProgram, _into.View()));
        }
        if (!fetched && IsCancelAsked()) {
            return std::unexpected(String(kCancelled));
        }
        return fetched;
    }

}  // namespace BECore
