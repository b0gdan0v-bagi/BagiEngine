#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/AppUpdate/AppDownload.h>
#include <Widgets/EditorLayout/AppUpdate/AppInstall.h>
#include <Widgets/EditorLayout/AppUpdate/AppSignIn.h>
#include <atomic>
#include <expected>

namespace BECore {

    /// The running copy of the app, one that a download can be held against
    struct InstalledApp {
        Path bundle;
        /// ReadUpdateRequirement
        String requirement;
        /// Why it cannot be replaced where it lies; empty when it can
        String refusal;
    };

    /// One sign-in under way, listening from its start
    class IAppSignIn {
    public:
        virtual ~IAppSignIn() = default;

        /// What the browser is to open
        [[nodiscard]] virtual const String& GetStartAddress() const = 0;
        /// Waits for the browser to come back and keeps the session. It blocks: a worker thread
        [[nodiscard]] virtual std::expected<void, String> Finish(const std::atomic<bool>& cancel) = 0;
    };

    /**
     * What AppUpdater asks of the outside world; a test stands in for it, so that no test reaches the network, opens a browser or reads the
     * running program. `Inspect`, `Download`, `Stage` and `IAppSignIn::Finish` block and run on a worker thread, the rest on the main thread,
     * except `IsRunningTwice`, which is asked on both.
     */
    class IAppUpdateServices {
    public:
        virtual ~IAppUpdateServices() = default;

        /// The running copy; an error says why it never updates itself
        [[nodiscard]] virtual std::expected<InstalledApp, String> Inspect() = 0;
        /// AppSessionFile
        [[nodiscard]] virtual Path SessionFile() = 0;
        [[nodiscard]] virtual std::expected<UniquePtr<IAppSignIn>, String> StartSignIn(const AppUpdateSite& site, const Path& sessionFile) = 0;
        [[nodiscard]] virtual std::expected<void, String> OpenBrowser(const String& address) = 0;
        [[nodiscard]] virtual std::expected<Path, AppDownloadFailure> Download(const AppDownloadRequest& request, const std::atomic<bool>& cancel) = 0;
        /// StageAppUpdate
        [[nodiscard]] virtual std::expected<Path, String> Stage(const AppUpdatePackage& package) = 0;
        /// The names of the editor documents with changes that are not saved
        [[nodiscard]] virtual Vector<String> FindUnsavedDocuments() = 0;
        /// Whether another process runs the program of this one
        [[nodiscard]] virtual bool IsRunningTwice() = 0;
        /// The folder of the open project; empty without one
        [[nodiscard]] virtual String ProjectFolder() = 0;
    };

    [[nodiscard]] UniquePtr<IAppUpdateServices> MakeDesktopAppUpdateServices();

    /// Whether a process other than this one runs the program at @p executable, a path with its links resolved. True also when the
    /// processes cannot be listed; false on every platform but macOS
    [[nodiscard]] bool IsRunByAnotherProcess(StringView executable);

}  // namespace BECore
