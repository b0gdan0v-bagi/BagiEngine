#pragma once

#include <BECore/File/Path.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/EditorLayout/AppUpdate/AppInstall.h>
#include <Widgets/EditorLayout/AppUpdate/AppUpdateServices.h>
#include <atomic>
#include <cstdint>
#include <expected>

namespace BECore {

    struct ReleaseOffer;

    /// Where the update of this run stands. `Unavailable` until the copy is known to be one that updates itself; `NeedsSignIn` and `Ready` wait
    /// for the person; `Restarting` has asked the program to quit
    CORE_ENUM(AppUpdateState, uint8_t, Unavailable, NeedsSignIn, Ready, SigningIn, Downloading, Checking, Restarting)

    /// A checked build that takes the place of the app once the program no longer reads it
    struct PendingAppInstall {
        Path app;
        Path candidate;
        Path staging;
        /// The project to open again; empty: none
        String projectFolder;
    };

    /**
     * @brief The update of the running app: sign-in, download, check and the restart, one for a run of the program.
     *
     * Its blocking steps run on a thread of its own, one at a time, and `Update` takes what they brought. Every failure is a toast and a log
     * line and leaves the installed app as it was. Destroying it cancels the step under way, waits for it and removes the staging folder,
     * unless that folder went into a PendingAppInstall. Main thread only.
     */
    class AppUpdater : public Singleton<AppUpdater> {
    public:
        ~AppUpdater() override;

        /// Takes the place of the desktop's services; before Offer
        void SetServices(UniquePtr<IAppUpdateServices> services) {
            _services = std::move(services);
        }

        /// The release above this program that was found at @p releaseAddress; only the first call counts
        void Offer(StringView releaseAddress, const ReleaseOffer& offer);

        /// Goes on with what a finished step brought
        void Update();

        /// The person's next step: the sign-in without a session, else the download and the restart. Nothing while a step runs
        void Advance();

        /// Ends the step under way; it is over at a later Update
        void Cancel();

        [[nodiscard]] AppUpdateState GetState() const {
            return _state;
        }

        /// The install the program is quitting for, once; the caller owns its staging folder from here
        [[nodiscard]] Optional<PendingAppInstall> TakePendingInstall();

    private:
        /// What a step on the worker thread leaves for the main thread to do
        using Continuation = MoveOnlyFunction<void()>;

        void RunOffMainThread(MoveOnlyFunction<Continuation()> step);
        /// Ready with a session or a checked build in hand, else NeedsSignIn
        [[nodiscard]] AppUpdateState OfferState() const;
        void SignIn();
        void Download();
        void TakeDownload(const std::expected<Path, AppDownloadFailure>& archive, const std::expected<Path, String>& candidate);
        /// Asks the program to quit for the checked build, unless that would lose work
        void Restart();
        void DropStaging();

        UniquePtr<IAppUpdateServices> _services;
        AppUpdateSite _site;
        uint64_t _build = 0;
        InstalledApp _installed;
        Path _sessionFile;
        Path _staging;
        /// The checked app in the staging folder; empty until then
        Path _candidate;
        Optional<PendingAppInstall> _pending;
        AppUpdateState _state = AppUpdateState::Unavailable;
        bool _offered = false;

        /// Written by the worker before `_done`, read by the main thread after it
        Continuation _continuation;
        std::atomic<bool> _done{false};
        std::atomic<bool> _cancel{false};
        /// The download is over and its file is being checked
        std::atomic<bool> _checking{false};
        Thread _worker;
    };

    /// The command of a program that waits for the process @p pid to end, removes @p staging (when not empty) and opens @p app, on
    /// @p projectFolder when not empty. Every path is an argument of its own, never a part of the script
    [[nodiscard]] Vector<String> MakeRelaunchCommand(uint32_t pid, const Path& app, const Path& staging, StringView projectFolder);

    /// Puts the build in place and has @p launch start the program that opens the app once this one has ended; a failed swap opens the old
    /// app. Only when nothing reads the bundle any more
    void InstallAppUpdate(const PendingAppInstall& install, FunctionRef<std::expected<void, String>(Span<const String>)> launch, AppRename rename = &RenameFile);

}  // namespace BECore
