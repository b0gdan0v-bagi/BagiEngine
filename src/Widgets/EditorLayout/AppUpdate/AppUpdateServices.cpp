#include "AppUpdateServices.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Utils/ToolProcess.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Widgets/EditorLayout/AppUpdate/AppBundle.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>

#if defined(PLATFORM_MACOS)
#include <libproc.h>
#include <unistd.h>
#endif

namespace BECore {

    namespace {

#if defined(PLATFORM_MACOS)
        /// Room for the processes started between the count and the listing
        constexpr size_t kSpareProcesses = 64;

        /// The program of the process @p pid; empty when the system does not tell
        String FindProgramOfProcess(pid_t pid) {
            Array<char, PROC_PIDPATHINFO_MAXSIZE> path;
            const int length = proc_pidpath(pid, path.data(), static_cast<uint32_t>(path.size()));
            return length > 0 ? String(path.data(), static_cast<size_t>(length)) : String();
        }
#endif

#if BE_WITH_REMOTE_CONTROL
        class DesktopSignIn final : public IAppSignIn {
        public:
            DesktopSignIn(SignInListener listener, const AppUpdateSite& site, const Path& sessionFile)
                : _listener(std::move(listener)), _site(site), _sessionFile(sessionFile), _verifier(MakeSignInVerifier()),
                  _address(MakeSignInStartAddress(site, MakeSignInChallenge(_verifier), _listener.GetPort())) {}

            const String& GetStartAddress() const override {
                return _address;
            }

            std::expected<void, String> Finish(const std::atomic<bool>& cancel) override {
                auto code = _listener.WaitForCode(cancel);
                if (!code) {
                    return std::unexpected(std::move(code.error()));
                }
                return ClaimAppSession(SignInClaim{.site = _site, .code = std::move(*code), .verifier = _verifier, .sessionFile = _sessionFile}, cancel);
            }

        private:
            SignInListener _listener;
            AppUpdateSite _site;
            Path _sessionFile;
            String _verifier;
            String _address;
        };
#endif

        class DesktopAppUpdateServices final : public IAppUpdateServices {
        public:
            std::expected<InstalledApp, String> Inspect() override {
#if BE_WITH_REMOTE_CONTROL
                const Optional<Path> bundle = FindRunningAppBundle();
                if (!bundle) {
                    return std::unexpected(String("it does not run from an .app"));
                }
                auto requirement = ReadUpdateRequirement(*bundle);
                if (!requirement) {
                    return std::unexpected(std::move(requirement.error()));
                }
                return InstalledApp{.bundle = *bundle, .requirement = std::move(*requirement), .refusal = FindReplaceRefusal(*bundle).value_or(String())};
#else
                return std::unexpected(String("this build cannot sign in"));
#endif
            }

            Path SessionFile() override {
                return AppSessionFile();
            }

            std::expected<UniquePtr<IAppSignIn>, String> StartSignIn([[maybe_unused]] const AppUpdateSite& site, [[maybe_unused]] const Path& sessionFile) override {
#if BE_WITH_REMOTE_CONTROL
                auto listener = SignInListener::Open();
                if (!listener) {
                    return std::unexpected(std::move(listener.error()));
                }
                return UniquePtr<IAppSignIn>(MakeUnique<DesktopSignIn>(std::move(*listener), site, sessionFile));
#else
                return std::unexpected(String("this build cannot sign in"));
#endif
            }

            std::expected<void, String> OpenBrowser(const String& address) override {
                if (const auto opened = OpenWithSystem(address); !opened) {
                    return std::unexpected(Format("cannot open the browser: {}", opened.error()));
                }
                return {};
            }

            std::expected<Path, AppDownloadFailure> Download(const AppDownloadRequest& request, const std::atomic<bool>& cancel) override {
                return DownloadAppBuild(request, cancel);
            }

            std::expected<Path, String> Stage(const AppUpdatePackage& package) override {
                return StageAppUpdate(package);
            }

            Vector<String> FindUnsavedDocuments() override {
                Vector<String> names;
                for (const EditorDocumentState& document : CoreManager::GetEditorDocuments().Collect()) {
                    if (document.dirty) {
                        names.push_back(document.name);
                    }
                }
                return names;
            }

            bool IsRunningTwice() override {
#if defined(PLATFORM_MACOS)
                // The system's own answer for both sides, so that two spellings of one path cannot differ
                const String own = FindProgramOfProcess(getpid());
                return own.empty() || IsRunByAnotherProcess(own);
#else
                return false;
#endif
            }

            String ProjectFolder() override {
                const StringView folder = CoreManager::GetFileSystem().GetProjectFolder().View();
                return String(folder.data(), folder.size());
            }
        };

    }  // namespace

    UniquePtr<IAppUpdateServices> MakeDesktopAppUpdateServices() {
        return MakeUnique<DesktopAppUpdateServices>();
    }

    bool IsRunByAnotherProcess([[maybe_unused]] StringView executable) {
#if defined(PLATFORM_MACOS)
        const int size = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
        if (size <= 0) {
            return true;
        }
        Vector<pid_t> processes(static_cast<size_t>(size) / sizeof(pid_t) + kSpareProcesses);
        const int filled = proc_listpids(PROC_ALL_PIDS, 0, processes.data(), static_cast<int>(processes.size() * sizeof(pid_t)));
        if (filled <= 0) {
            return true;
        }
        processes.resize(static_cast<size_t>(filled) / sizeof(pid_t));
        const pid_t own = getpid();
        return std::any_of(processes.begin(), processes.end(), [&](pid_t pid) { return pid > 0 && pid != own && StringView(FindProgramOfProcess(pid)) == executable; });
#else
        return false;
#endif
    }

}  // namespace BECore
