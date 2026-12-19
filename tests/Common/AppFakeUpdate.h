#pragma once

#include <BECore/Format/Format.h>
#include <Common/TestFiles.h>
#include <SDL3/SDL_timer.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>
#include <Widgets/EditorLayout/AppUpdate/AppUpdater.h>
#include <atomic>

namespace BECore::Tests {

    inline constexpr StringView kUpdateOrigin = "https://releases.example";
    inline constexpr StringView kUpdateAddress = "https://releases.example/api/v1/apps/editor-mac/latest";
    inline constexpr StringView kUpdatePage = "https://releases.example/editor-mac/";

    /// What the fake services are told to answer and what they were asked. A test sets it between two calls of the updater
    struct FakeUpdateWorld {
        Path app;
        Path sessionFile;
        /// Not empty: the copy never updates itself
        String inspectError;
        String refusal;
        /// The sign-in and the download wait for a cancel or for this to become false
        std::atomic<bool> hold{false};
        Optional<AppDownloadError> downloadError;
        String stageError;
        Vector<String> unsaved;
        bool runsTwice = false;
        String project;
        Vector<String> opened;
        std::atomic<int> downloads{0};
        std::atomic<bool> inspected{false};
    };

    class FakeAppSignIn final : public IAppSignIn {
    public:
        FakeAppSignIn(FakeUpdateWorld& world, String origin) : _world(world), _origin(std::move(origin)), _address(Format("{}/auth/app/start", _origin)) {}

        const String& GetStartAddress() const override {
            return _address;
        }

        std::expected<void, String> Finish(const std::atomic<bool>& cancel) override {
            while (_world.hold.load() && !cancel.load()) {
                SDL_Delay(1);
            }
            if (cancel.load()) {
                return std::unexpected(String("cancelled"));
            }
            return SaveAppSession(_world.sessionFile, _origin, "session=1");
        }

    private:
        FakeUpdateWorld& _world;
        String _origin;
        String _address;
    };

    /// The outside world of AppUpdater in memory and in the folders of the world's paths
    class FakeAppUpdateServices final : public IAppUpdateServices {
    public:
        explicit FakeAppUpdateServices(FakeUpdateWorld& world) : _world(world) {}

        std::expected<InstalledApp, String> Inspect() override {
            _world.inspected = true;
            if (!_world.inspectError.empty()) {
                return std::unexpected(_world.inspectError);
            }
            return InstalledApp{.bundle = _world.app, .requirement = "identifier \"test\"", .refusal = _world.refusal};
        }

        Path SessionFile() override {
            return _world.sessionFile;
        }

        std::expected<UniquePtr<IAppSignIn>, String> StartSignIn(const AppUpdateSite& site, const Path&) override {
            return UniquePtr<IAppSignIn>(MakeUnique<FakeAppSignIn>(_world, site.origin));
        }

        std::expected<void, String> OpenBrowser(const String& address) override {
            _world.opened.push_back(address);
            return {};
        }

        std::expected<Path, AppDownloadFailure> Download(const AppDownloadRequest& request, const std::atomic<bool>& cancel) override {
            ++_world.downloads;
            const Path archive = request.folder / "build.zip";
            WriteFile(archive, "zip");
            while (_world.hold.load() && !cancel.load()) {
                SDL_Delay(1);
            }
            if (cancel.load()) {
                return std::unexpected(AppDownloadFailure{.reason = AppDownloadError::Cancelled, .message = "cancelled"});
            }
            if (_world.downloadError) {
                return std::unexpected(AppDownloadFailure{.reason = *_world.downloadError, .message = "the site refused"});
            }
            return archive;
        }

        std::expected<Path, String> Stage(const AppUpdatePackage& package) override {
            if (!_world.stageError.empty()) {
                return std::unexpected(_world.stageError);
            }
            Path candidate = package.staging / "New.app";
            WriteFile(candidate / "build.txt", "new");
            return candidate;
        }

        Vector<String> FindUnsavedDocuments() override {
            return _world.unsaved;
        }

        bool IsRunningTwice() override {
            return _world.runsTwice;
        }

        String ProjectFolder() override {
            return _world.project;
        }

    private:
        FakeUpdateWorld& _world;
    };

}  // namespace BECore::Tests
