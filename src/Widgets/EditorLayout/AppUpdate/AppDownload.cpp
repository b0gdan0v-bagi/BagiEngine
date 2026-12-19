#include "AppDownload.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/EditorLayout/AppUpdate/AppBundle.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>

namespace BECore {

    namespace {

        constexpr StringView kShasum = "/usr/bin/shasum";
        constexpr StringView kDigestHeader = "x-content-sha256";
        constexpr size_t kDigestCharacters = 64;
        /// Far above a packed editor: a longer answer is not one
        constexpr uint64_t kMaxArchiveBytes = uint64_t{2} * 1024 * 1024 * 1024;
        /// A transfer slower than this for that long has stalled. A limit of the whole time would cut a slow line that still works
        constexpr uint32_t kStallBytesPerSecond = 1024;
        constexpr uint32_t kStallSeconds = 60;
        /// Hashing a whole archive on a slow disk, far past what a sound run takes
        constexpr uint32_t kDigestTimeoutMs = 10 * 60 * 1000;
        constexpr int kStatusOk = 200;
        constexpr int kStatusUnauthorized = 401;
        constexpr int kStatusForbidden = 403;
        constexpr int kStatusNotFound = 404;
        constexpr StringView kConfigName = "download.curl";

        std::unexpected<AppDownloadFailure> Fail(AppDownloadError reason, String message) {
            return std::unexpected(AppDownloadFailure{.reason = reason, .message = std::move(message)});
        }

        bool IsDigest(StringView text) {
            return text.size() == kDigestCharacters && std::all_of(text.begin(), text.end(), AsciiText::IsHexDigit);
        }

        std::expected<void, AppDownloadFailure> CheckDigest(const Path& archive, StringView declared) {
            const StringView argv[] = {kShasum, "-a", "256", archive.View()};
            const auto done = RunSystemTool(argv, ToolRunLimits{.timeoutMs = kDigestTimeoutMs});
            if (!done) {
                return Fail(AppDownloadError::Failed, done.error());
            }
            const Optional<StringView> digest = TextReader(done->standardOutput).ReadToken();
            if (!digest || !AsciiText::EqualsIgnoreCase(*digest, declared)) {
                return Fail(AppDownloadError::WrongDigest, "the downloaded file is not the one the site declares");
            }
            return {};
        }

        std::expected<void, AppDownloadFailure> Transfer(const AppDownloadRequest& request, const String& cookie, const Path& archive, const std::atomic<bool>& cancel) {
            const CurlRequest curl{.program = request.program,
                                   .options = {"--max-filesize", Format("{}", kMaxArchiveBytes), "--speed-limit", Format("{}", kStallBytesPerSecond), "--speed-time", Format("{}", kStallSeconds),
                                               "--output", String(archive.View())},
                                   .url = MakeDownloadAddress(request.site, request.build),
                                   .cookie = cookie,
                                   .configFile = request.folder / kConfigName};
            const auto answer = RunCurlRequest(curl, cancel);
            if (!answer) {
                return Fail(AppDownloadError::Failed, answer.error());
            }
            const auto declared = ReadDownloadAnswer(*answer);
            if (!declared) {
                return std::unexpected(declared.error());
            }
            return CheckDigest(archive, *declared);
        }

    }  // namespace

    String MakeDownloadAddress(const AppUpdateSite& site, uint64_t build) {
        return Format("{}/{}/{}.zip", site.origin, site.page, build);
    }

    std::expected<String, AppDownloadFailure> ReadDownloadAnswer(const CurlAnswer& answer) {
        if (answer.exitCode != 0) {
            return Fail(AppDownloadError::Failed, Format("curl ended with {}: {}", answer.exitCode, answer.error));
        }
        if (answer.httpStatus == kStatusUnauthorized) {
            return Fail(AppDownloadError::SignInAgain, "the session has ended: sign in again");
        }
        if (answer.httpStatus == kStatusForbidden) {
            return Fail(AppDownloadError::NoAccess, "this account has no access to the builds");
        }
        if (answer.httpStatus == kStatusNotFound) {
            return Fail(AppDownloadError::NotFound, "the site has no file of this build");
        }
        if (answer.httpStatus != kStatusOk) {
            return Fail(AppDownloadError::Failed, Format("the site answered with status {}", answer.httpStatus));
        }
        const Vector<String> digests = FindResponseHeaders(answer.headers, kDigestHeader);
        if (digests.size() != 1 || !IsDigest(digests.front())) {
            return Fail(AppDownloadError::NoDigest, "the site declares no sha256 of the file");
        }
        return digests.front();
    }

    std::expected<Path, AppDownloadFailure> DownloadAppBuild(const AppDownloadRequest& request, const std::atomic<bool>& cancel) {
        const Optional<String> cookie = LoadAppSession(request.sessionFile, request.site.origin);
        if (!cookie) {
            return Fail(AppDownloadError::SignInAgain, "there is no session: sign in");
        }
        Path archive = request.folder / Format("{}.zip", request.build);
        const auto done = Transfer(request, *cookie, archive, cancel);
        if (done) {
            return archive;
        }
        if (GetFileInfo(archive.View())) {
            if (const auto removed = RemoveFile(archive.View()); !removed) {
                LOG_WARNING("Editor: the download stays: {}", removed.error());
            }
        }
        if (cancel.load()) {
            return Fail(AppDownloadError::Cancelled, "cancelled");
        }
        if (done.error().reason == AppDownloadError::SignInAgain) {
            RemoveAppSession(request.sessionFile);
        }
        return std::unexpected(done.error());
    }

}  // namespace BECore
