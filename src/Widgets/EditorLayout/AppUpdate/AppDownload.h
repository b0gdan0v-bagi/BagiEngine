#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/EditorLayout/AppUpdate/AppSignIn.h>
#include <Widgets/EditorLayout/AppUpdate/CurlRequest.h>
#include <atomic>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Why no checked file came. `SignInAgain` is the one a new sign-in cures; `NoAccess` is an account without the right to the page
    CORE_ENUM(AppDownloadError, uint8_t, SignInAgain, NoAccess, NotFound, NoDigest, WrongDigest, Cancelled, Failed)

    struct AppDownloadFailure {
        AppDownloadError reason = AppDownloadError::Failed;
        String message;
    };

    struct AppDownloadRequest {
        AppUpdateSite site;
        uint64_t build = 0;
        /// The session of the site; removed when the site no longer takes it
        Path sessionFile;
        /// Gets the file; the staging folder of the update
        Path folder;
        StringView program = kCurlProgram;
    };

    /// The file of a build: `<the page of the offer><build>.zip`
    [[nodiscard]] String MakeDownloadAddress(const AppUpdateSite& site, uint64_t build);

    /// The sha256 the site declares for the file it sent, or why the answer holds no file to trust
    [[nodiscard]] std::expected<String, AppDownloadFailure> ReadDownloadAnswer(const CurlAnswer& answer);

    /**
     * Downloads the build with the session and holds it against the digest of the answer. Gives the file; a failure or a cancel leaves none.
     * It blocks for as long as the transfer takes: not for the main thread.
     */
    [[nodiscard]] std::expected<Path, AppDownloadFailure> DownloadAppBuild(const AppDownloadRequest& request, const std::atomic<bool>& cancel);

}  // namespace BECore
