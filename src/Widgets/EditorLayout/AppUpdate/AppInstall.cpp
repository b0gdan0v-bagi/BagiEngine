#include "AppInstall.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <Widgets/EditorLayout/AppUpdate/AppBundle.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kZipinfo = "/usr/bin/zipinfo";
        constexpr StringView kDitto = "/usr/bin/ditto";

        constexpr StringView kUnpackFolder = "unpacked";
        constexpr StringView kRetiredApp = "old.app";
        constexpr StringView kBundleExtension = ".app";
        constexpr StringView kIdentifierKey = "CFBundleIdentifier";
        constexpr StringView kBuildKey = "CFBundleVersion";

        /// The listing has a line per file of the app
        constexpr size_t kMaxListingBytes = size_t{16} * 1024 * 1024;
        /// Unpacking and hashing a whole app on a slow disk, far past what a sound run takes
        constexpr uint32_t kAppToolTimeoutMs = 10 * 60 * 1000;
        constexpr ToolRunLimits kAppToolLimits{.timeoutMs = kAppToolTimeoutMs, .maxOutputBytes = kMaxListingBytes};

        std::expected<void, String> CheckArchiveNames(const Path& archive) {
            const StringView argv[] = {kZipinfo, "-1", archive.View()};
            const auto listing = RunSystemTool(argv, kAppToolLimits);
            if (!listing) {
                return std::unexpected(listing.error());
            }
            TextReader reader(listing->standardOutput);
            while (const Optional<StringView> name = reader.ReadLine()) {
                if (!IsSafeArchiveName(*name)) {
                    return std::unexpected(Format("the archive holds a path that leaves its folder: '{}'", *name));
                }
            }
            return {};
        }

        /// The one `*.app` at the top of @p folder, a real folder
        std::expected<Path, String> FindUnpackedApp(const Path& folder) {
            Vector<Path> apps;
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView name, FileKind) {
                if (name.ends_with(kBundleExtension)) {
                    apps.push_back(folder / name);
                }
                return true;
            });
            if (!walked) {
                return std::unexpected(walked.error());
            }
            if (apps.size() != 1) {
                return std::unexpected(Format("the archive holds {} apps in place of one", apps.size()));
            }
            const Optional<FileInfo> info = GetFileInfo(apps.front());
            if (IsSymbolicLink(apps.front()) || !info || info->kind != FileKind::Directory) {
                return std::unexpected(String("the app of the archive is not a folder"));
            }
            return std::move(apps.front());
        }

        std::expected<uint64_t, String> ReadBuild(const Path& app) {
            const auto text = ReadBundleValue(app, kBuildKey);
            if (!text) {
                return std::unexpected(text.error());
            }
            const Optional<uint64_t> build = StringUtils::ParseNumber<uint64_t>(*text);
            if (!build) {
                return std::unexpected(Format("the build '{}' of '{}' is no whole number", *text, app.View()));
            }
            return *build;
        }

        std::expected<void, String> CheckSameProgram(const Path& candidate, const AppUpdatePackage& package) {
            const auto installedId = ReadBundleValue(package.app, kIdentifierKey);
            const auto id = ReadBundleValue(candidate, kIdentifierKey);
            if (!installedId || !id) {
                return std::unexpected(!installedId ? installedId.error() : id.error());
            }
            if (*id != *installedId) {
                return std::unexpected(Format("the downloaded app is '{}', not '{}'", *id, *installedId));
            }
            const auto installedBuild = ReadBuild(package.app);
            const auto build = ReadBuild(candidate);
            if (!installedBuild || !build) {
                return std::unexpected(!installedBuild ? installedBuild.error() : build.error());
            }
            if (*build != package.build) {
                return std::unexpected(Format("the downloaded app is build {}, the offer was build {}", *build, package.build));
            }
            if (*build <= *installedBuild) {
                return std::unexpected(Format("build {} is not above the installed build {}", *build, *installedBuild));
            }
            return {};
        }

        std::expected<Path, String> UnpackAndCheck(const AppUpdatePackage& package) {
            // Before anything is written
            if (const auto names = CheckArchiveNames(package.archive); !names) {
                return std::unexpected(names.error());
            }
            const Path unpacked = package.staging / kUnpackFolder;
            const StringView unpack[] = {kDitto, "-x", "-k", package.archive.View(), unpacked.View()};
            if (const auto done = RunSystemTool(unpack, kAppToolLimits); !done) {
                return std::unexpected(done.error());
            }
            auto candidate = FindUnpackedApp(unpacked);
            if (!candidate) {
                return std::unexpected(std::move(candidate.error()));
            }
            if (const auto same = CheckSameProgram(*candidate, package); !same) {
                return std::unexpected(same.error());
            }
            if (const auto signature = VerifySignature(*candidate, package.requirement, kAppToolLimits); !signature) {
                return std::unexpected(Format("the downloaded app is not signed as the installed one: {}", signature.error()));
            }
            return candidate;
        }

    }  // namespace

    bool IsSafeArchiveName(StringView name) {
        if (name.empty() || name.front() == '/') {
            return false;
        }
        while (!name.empty()) {
            const size_t slash = name.find('/');
            if (name.substr(0, slash) == "..") {
                return false;
            }
            name = slash == StringView::npos ? StringView() : name.substr(slash + 1);
        }
        return true;
    }

    std::expected<Path, String> MakeStagingFolder(const Path& app) {
        const Path staging = app.Parent() / Format(".{}.update-{:08x}", app.Stem().View(), std::random_device{}());
        if (const auto made = CreateDirectories(staging); !made) {
            return std::unexpected(made.error());
        }
        return staging;
    }

    void RemoveStagingFolder(const Path& staging) {
        if (const auto removed = RemoveTree(staging); !removed) {
            LOG_WARNING("Editor: the folder of an update stays: {}", removed.error());
        }
    }

    std::expected<Path, String> StageAppUpdate(const AppUpdatePackage& package) {
        auto candidate = UnpackAndCheck(package);
        if (!candidate) {
            RemoveStagingFolder(package.staging);
        }
        return candidate;
    }

    Path MakeRetiredAppPath(const Path& staging) {
        return staging / kRetiredApp;
    }

    std::expected<void, AppSwapFailure> SwapApp(const Path& app, const Path& candidate, const Path& staging, AppRename rename) {
        const Path retired = MakeRetiredAppPath(staging);
        if (const auto moved = rename(app.View(), retired.View()); !moved) {
            return std::unexpected(AppSwapFailure{.message = moved.error()});
        }
        if (const auto placed = rename(candidate.View(), app.View()); !placed) {
            const auto restored = rename(retired.View(), app.View());
            if (!restored) {
                return std::unexpected(AppSwapFailure{.message = Format("{}; the old app is at '{}': {}", placed.error(), retired.View(), restored.error()), .oldAppStaged = true});
            }
            return std::unexpected(AppSwapFailure{.message = placed.error()});
        }
        return {};
    }

}  // namespace BECore
