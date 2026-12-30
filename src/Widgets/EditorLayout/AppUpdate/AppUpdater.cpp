#include "AppUpdater.h"

#include <BECore/Application/RunMode.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Time/FrameWake.h>
#include <Events/ApplicationEvents.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>
#include <Widgets/EditorLayout/EditorLeaveQuestion.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
#include <Widgets/Feedback/ToastEvents.h>

#if defined(PLATFORM_MACOS)
#include <unistd.h>
#endif

namespace BECore {

    namespace {

        constexpr StringView kShell = "/bin/sh";
        /// `$0`, the name the shell reports errors under
        constexpr StringView kRelaunchName = "bagi-relaunch";
        constexpr StringView kRelaunchScript = "pid=$1; staging=$2; shift 2\n"
                                               "while kill -0 \"$pid\" 2>/dev/null; do sleep 0.2; done\n"
                                               "[ -z \"$staging\" ] || /bin/rm -rf -- \"$staging\"\n"
                                               "exec /usr/bin/open -n \"$@\"\n";

        void Tell(ToastLevel level, StringView text) {
            LOG_INFO("Editor: update: {}", text);
            EditorToastEvent::Emit(level, Format("Update: {}", text));
        }

        void Fail(StringView reason) {
            LOG_WARNING("Editor: update: {}", reason);
            EditorToastEvent::Emit(ToastLevel::Error, Format("Update: {}", reason));
        }

        uint32_t OwnProcessId() {
#if defined(PLATFORM_MACOS)
            return static_cast<uint32_t>(getpid());
#else
            return 0;  // no other platform installs
#endif
        }

    }  // namespace

    AppUpdater::~AppUpdater() {
        _cancel.store(true);
        if (_worker.joinable()) {
            _worker.join();
        }
        if (!_pending) {
            DropStaging();
        }
    }

    void AppUpdater::Offer(StringView releaseAddress, const ReleaseOffer& offer) {
        if (_offered) {
            return;
        }
        _offered = true;
        const Optional<AppUpdateSite> site = ParseUpdateSite(releaseAddress, offer.url);
        if (!site || offer.build == 0 || !Thread::kAvailable) {
            LOG_INFO("Editor: no self-update: the release is not a build of a site that signs a program in");
            return;
        }
        _site = *site;
        _build = offer.build;
        if (!_services) {
            _services = MakeDesktopAppUpdateServices();
        }
        RunOffMainThread([this, services = _services.get()]() -> Continuation {
            auto installed = services->Inspect();
            // Another copy may be using one. The relaunch script of a finished update needs none: it waits only while its old process lives
            if (installed && installed->refusal.empty() && !services->IsRunningTwice()) {
                RemoveLeftoverStagingFolders(installed->bundle);
            }
            return [this, installed = std::move(installed)]() mutable {
                if (!installed) {
                    LOG_INFO("Editor: this copy does not update itself: {}", installed.error());
                    return;
                }
                _installed = std::move(*installed);
                _sessionFile = _services->SessionFile();
                _state = OfferState();
            };
        });
    }

    void AppUpdater::Update() {
        if (_worker.joinable() && _done.load(std::memory_order_acquire)) {
            _worker.join();
            Continuation next = std::move(_continuation);
            next();
        }
        if (_state == AppUpdateState::Downloading && _checking.load()) {
            _state = AppUpdateState::Checking;
        }
    }

    void AppUpdater::Advance() {
        if (_state != AppUpdateState::NeedsSignIn && _state != AppUpdateState::Ready) {
            return;
        }
        if (!_installed.refusal.empty()) {
            Fail(_installed.refusal);
        } else if (_state == AppUpdateState::NeedsSignIn) {
            SignIn();
        } else if (_candidate.Empty()) {
            Download();
        } else {
            Restart();
        }
    }

    void AppUpdater::Cancel() {
        if (_state == AppUpdateState::SigningIn || _state == AppUpdateState::Downloading || _state == AppUpdateState::Checking) {
            _cancel.store(true);
        }
    }

    Optional<PendingAppInstall> AppUpdater::TakePendingInstall() {
        Optional<PendingAppInstall> pending = std::move(_pending);
        _pending.reset();
        if (pending) {
            _staging = Path();
            _candidate = Path();
        }
        return pending;
    }

    void AppUpdater::RunOffMainThread(MoveOnlyFunction<Continuation()> step) {
        ASSERT(!_worker.joinable(), "one step at a time");
        _cancel.store(false);
        _checking.store(false);
        _done.store(false);
        _worker = Thread("App update", [this, step = std::move(step)]() mutable {
            _continuation = step();
            _done.store(true, std::memory_order_release);
            WakeMainLoop();
        });
    }

    AppUpdateState AppUpdater::OfferState() const {
        return !_candidate.Empty() || LoadAppSession(_sessionFile, _site.origin) ? AppUpdateState::Ready : AppUpdateState::NeedsSignIn;
    }

    void AppUpdater::SignIn() {
        auto started = _services->StartSignIn(_site, _sessionFile);
        if (!started) {
            Fail(started.error());
            return;
        }
        UniquePtr<IAppSignIn> attempt = std::move(*started);
        if (const auto opened = _services->OpenBrowser(attempt->GetStartAddress()); !opened) {
            Fail(opened.error());
            return;
        }
        _state = AppUpdateState::SigningIn;
        RunOffMainThread([this, attempt = std::move(attempt)]() mutable -> Continuation {
            return [this, done = attempt->Finish(_cancel)] {
                _state = OfferState();
                if (done && _state == AppUpdateState::Ready) {
                    Tell(ToastLevel::Success, "signed in. Choose 'Update and restart' when you are ready");
                } else if (_cancel.load()) {
                    LOG_INFO("Editor: update: the sign-in is cancelled");
                } else {
                    Fail(done ? String("the session could not be kept") : done.error());
                }
            };
        });
    }

    void AppUpdater::Download() {
        auto staging = MakeStagingFolder(_installed.bundle);
        if (!staging) {
            Fail(staging.error());
            return;
        }
        _staging = std::move(*staging);
        _state = AppUpdateState::Downloading;
        AppDownloadRequest request{.site = _site, .build = _build, .sessionFile = _sessionFile, .folder = _staging};
        AppUpdatePackage package{.app = _installed.bundle, .staging = _staging, .build = _build, .requirement = _installed.requirement};
        RunOffMainThread([this, services = _services.get(), request = std::move(request), package = std::move(package)]() mutable -> Continuation {
            std::expected<Path, AppDownloadFailure> archive = services->Download(request, _cancel);
            std::expected<Path, String> candidate = std::unexpected(String());
            if (archive && !_cancel.load()) {
                _checking.store(true);
                WakeMainLoop();
                package.archive = *archive;
                candidate = services->Stage(package);
            }
            return [this, archive = std::move(archive), candidate = std::move(candidate)] { TakeDownload(archive, candidate); };
        });
    }

    void AppUpdater::TakeDownload(const std::expected<Path, AppDownloadFailure>& archive, const std::expected<Path, String>& candidate) {
        if (_cancel.load()) {
            DropStaging();
            _state = OfferState();
            LOG_INFO("Editor: update: the download is cancelled");
        } else if (!archive) {
            DropStaging();
            _state = archive.error().reason == AppDownloadError::SignInAgain ? AppUpdateState::NeedsSignIn : OfferState();
            Fail(archive.error().message);
        } else if (!candidate) {
            DropStaging();
            _state = OfferState();
            Fail(candidate.error());
        } else {
            _candidate = *candidate;
            _state = AppUpdateState::Ready;
            Restart();
        }
    }

    void AppUpdater::Restart() {
        // A download ends at any moment, and such text is in no document that could count as unsaved
        if (IsTypingIntoField()) {
            Tell(ToastLevel::Warning, "finish typing, then choose 'Update and restart'");
            return;
        }
        const Vector<String> unsaved = _services->FindUnsavedDocuments();
        if (!unsaved.empty()) {
            String names;
            for (const String& name : unsaved) {
                names.append(names.empty() ? "" : ", ");
                names.append(name);
            }
            Tell(ToastLevel::Warning, Format("save first ({}), then choose 'Update and restart'", names));
            return;
        }
        if (_services->IsRunningTwice()) {
            Tell(ToastLevel::Warning, "close the other windows of this app, then choose 'Update and restart'");
            return;
        }
        _pending = PendingAppInstall{.app = _installed.bundle, .candidate = _candidate, .staging = _staging, .projectFolder = _services->ProjectFolder()};
        _state = AppUpdateState::Restarting;
        Tell(ToastLevel::Info, Format("restarting into build {}", _build));
        ApplicationEvents::QuitEvent::Emit();
    }

    void AppUpdater::DropStaging() {
        if (!_staging.Empty() && GetFileInfo(_staging.View())) {
            RemoveStagingFolder(_staging);
        }
        _staging = Path();
        _candidate = Path();
    }

    Vector<String> MakeRelaunchCommand(uint32_t pid, const Path& app, const Path& staging, StringView projectFolder) {
        const auto text = [](StringView view) { return String(view.data(), view.size()); };
        Vector<String> command = {text(kShell), "-c", text(kRelaunchScript), text(kRelaunchName), Format("{}", pid), text(staging.View()), text(app.View())};
        if (!projectFolder.empty()) {
            command.emplace_back("--args");
            command.push_back(text(RunModeArguments::kEditor));
            command.push_back(Format("{}={}", kProjectFlag, projectFolder));
        }
        return command;
    }

    void InstallAppUpdate(const PendingAppInstall& install, FunctionRef<std::expected<void, String>(Span<const String>)> launch, AppRename rename) {
        Path app = install.app;
        Path staging = install.staging;
        if (const auto swapped = SwapApp(install.app, install.candidate, install.staging, rename); !swapped) {
            LOG_ERROR("Editor: update: the app is not replaced: {}", swapped.error().message);
            if (swapped.error().oldAppStaged) {
                // The only copy of the old app is in that folder
                app = MakeRetiredAppPath(install.staging);
                staging = Path();
            }
        }
        const Vector<String> command = MakeRelaunchCommand(OwnProcessId(), app, staging, install.projectFolder);
        if (const auto launched = launch({command.data(), command.size()}); !launched) {
            LOG_ERROR("Editor: update: the app is not started again: {}", launched.error());
        }
    }

}  // namespace BECore
