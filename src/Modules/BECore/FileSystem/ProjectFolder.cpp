#include "ProjectFolder.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Config/XmlTextPatch.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Utils/VersionText.h>
#include <Generated/ProjectFolder.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kContentFolder = "config";
        constexpr StringView kContentExtension = ".xml";

        bool IsFileOfKind(const Path& path, FileKind kind) {
            const Optional<FileInfo> info = GetFileInfo(path.View());
            return info.has_value() && info->kind == kind;
        }

        void AddContentFile(const Path& file, ProjectContentVersions& versions) {
            XmlDocument document;
            if (!document.LoadFromFile(file)) {
                return;
            }
            const pugi::xml_node root = document.GetRoot().GetPugiNode();
            if (!root || !IsContentRoot(root.name())) {
                return;
            }
            if (const auto version = GetContentVersion(root)) {
                versions.oldest = std::min(versions.oldest, *version);
                versions.newest = std::max(versions.newest, *version);
            }
        }

        void WarnOfNewerEngine(const Path& folder, const ProjectManifest& manifest) {
            if (manifest._engineVersion.empty()) {
                return;
            }
            const auto recorded = ParseVersion(manifest._engineVersion);
            if (!recorded) {
                LOG_WARNING("'{}': engineVersion '{}' of the manifest is no version", folder.View(), manifest._engineVersion);
                return;
            }
            if (IsNewerThanEngine(*recorded)) {
                LOG_WARNING("'{}' was saved by engine {}, this program is {}", folder.View(), manifest._engineVersion, kEngineVersion);
            }
        }

        std::expected<void, String> CheckNotNewer(const Path& folder, const ProjectContentVersions& versions) {
            if (versions.newest > kContentVersion) {
                return std::unexpected(Format("'{}': content version {} is newer than this program reads ({}): update the editor", folder.View(), versions.newest, kContentVersion));
            }
            return {};
        }

        String OlderContentLine(const Path& folder, uint32_t version) {
            return Format("'{}': content version {}, this program reads {}", folder.View(), version, kContentVersion);
        }

        /// The record of @p folder while its files are still the recorded ones
        Optional<ProjectBuildRecord> UneditedRecord(const Path& folder) {
            Optional<ProjectBuildRecord> record = ReadProjectBuildRecord(folder);
            if (!record || record->files.empty()) {
                return std::nullopt;
            }
            const auto files = HashProjectFiles(folder);
            if (!files || files->fingerprint != record->files) {
                return std::nullopt;
            }
            return record;
        }

        /// Records the files of @p folder as they are now as those of @p record; a failure is a logged warning, since the project opens all the same
        void RenewRecord(const Path& folder, ProjectBuildRecord record) {
            constexpr StringView kWarning = "The migrated files of '{}' will count as edited: {}";
            auto files = HashProjectFiles(folder);
            if (!files) {
                LOG_WARNING(kWarning, folder.View(), files.error());
                return;
            }
            record.files = std::move(files->fingerprint);
            record.stamp = std::move(files->stamp);
            if (const auto written = WriteProjectBuildRecord(folder, record); !written) {
                LOG_WARNING(kWarning, folder.View(), written.error());
            }
        }

        /// Refuses newer content and has older content migrated, so that every content file is at kContentVersion on success
        std::expected<void, String> BringContentUpToDate(const CommandLine& commandLine, const Path& folder, const ProjectManifest& manifest, ProjectMigrator migrate) {
            const ProjectContentVersions found = ReadProjectContentVersions(folder, manifest);
            if (auto notNewer = CheckNotNewer(folder, found); !notNewer) {
                return notNewer;
            }
            if (found.oldest >= kContentVersion) {
                return {};
            }
            const String older = OlderContentLine(folder, found.oldest);
            // A run with an overlay promises to leave every file it opens as it was
            if (commandLine.Find(kContentOverlayFlag)) {
                return std::unexpected(
                    Format("{}, and with {} nothing is migrated. Open it once without the flag, or run: python3 <engine>/tools/migrate/migrate.py \"{}\"", older, kContentOverlayFlag, folder.View()));
            }
            const Path project = AbsoluteNormalPath(folder);
            const Path backup = project / kProjectBackupFolder / "content-{}"_format(found.oldest);
            // A migration is no edit of the person's: asked before it, while the files can still be told from edited ones
            Optional<ProjectBuildRecord> unedited = UneditedRecord(project);
            if (auto migrated = migrate(project, backup); !migrated) {
                return std::unexpected(Format("{}: {}", older, migrated.error()));
            }
            // The files decide, not the answer of the migrator
            const ProjectContentVersions left = ReadProjectContentVersions(folder, manifest);
            if (left.oldest < kContentVersion) {
                return std::unexpected(Format("'{}': content version {} is left after the migration", folder.View(), left.oldest));
            }
            if (unedited) {
                RenewRecord(project, std::move(*unedited));
            }
            return CheckNotNewer(folder, left);
        }

    }  // namespace

    std::expected<ProjectManifest, String> ReadProjectManifest(const Path& folder) {
        const Path file = folder / kProjectManifestFile;
        if (!IsFileOfKind(file, FileKind::File)) {
            return std::unexpected(Format("'{}' is no project: it has no {}", folder.View(), kProjectManifestFile));
        }
        XmlDocument document;
        if (!document.LoadFromFile(file)) {
            return std::unexpected(Format("'{}' cannot be read as XML", file.View()));
        }
        const XmlNode root = document.GetRoot();
        if (!root || StringView(root.GetPugiNode().name()) != kProjectManifestElement) {
            return std::unexpected(Format("'{}': the root element must be <{}>", file.View(), kProjectManifestElement));
        }

        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(DiagnosticsMode::Warn);
        deserializer.SetStrictValues(true);
        deserializer.LoadFromXmlNode(root);
        ProjectManifest manifest;
        manifest.Deserialize(deserializer);
        deserializer.FinishLoad();
        LogDeserializeErrors(file.View(), deserializer);
        if (deserializer.HasErrors()) {
            return std::unexpected(Format("'{}': {}", file.View(), deserializer.GetErrors().front().errorMessage));
        }
        if (manifest._name.empty() || manifest._startScene.Empty()) {
            return std::unexpected(Format("'{}': <{}> needs the attributes name and startScene, neither empty", file.View(), kProjectManifestElement));
        }
        return manifest;
    }

    Path FindManifestRoot(const Vector<Path>& roots) {
        for (auto root = roots.rbegin(); root != roots.rend(); ++root) {
            if (IsFileOfKind(*root / kProjectManifestFile, FileKind::File)) {
                return *root;
            }
        }
        return {};
    }

    ProjectContentVersions ReadProjectContentVersions(const Path& folder, const ProjectManifest& manifest) {
        ProjectContentVersions versions;
        if (manifest._contentVersion) {
            versions.newest = std::max(versions.newest, *manifest._contentVersion);
        }
        const Path config = folder / kContentFolder;
        if (!IsFileOfKind(config, FileKind::Directory)) {
            return versions;
        }
        const auto walked = WalkDirectory(config.View(), WalkMode::Tree, [&config, &versions](StringView relativePath, FileKind kind) {
            if (kind == FileKind::File && relativePath.ends_with(kContentExtension)) {
                AddContentFile(config / relativePath, versions);
            }
            return true;
        });
        if (!walked) {
            LOG_WARNING("The content versions of '{}' are unknown: {}", config.View(), walked.error());
        }
        return versions;
    }

    std::expected<void, String> StampProjectManifest(const Path& folder) {
        const Path file = folder / kProjectManifestFile;
        const auto text = ReadTextFile(file.View());
        if (!text) {
            return std::unexpected(text.error());
        }
        pugi::xml_document document;
        String error;
        if (!XmlTextPatch::Parse(*text, document, error)) {
            return std::unexpected(Format("'{}': {}", file.View(), error));
        }
        const pugi::xml_node root = document.document_element();
        if (StringView(root.name()) != kProjectManifestElement) {
            return std::unexpected(Format("'{}': the root element must be <{}>", file.View(), kProjectManifestElement));
        }

        const String contentVersion = "{}"_format(kContentVersion);
        if (StringView(root.attribute(kEngineVersionAttribute.data()).value()) == kEngineVersion && StringView(root.attribute(kContentVersionAttribute.data()).value()) == contentVersion) {
            return {};
        }
        XmlTextPatch::ElementEdit edit;
        edit.element = root;
        edit.attributes.push_back({String(kEngineVersionAttribute), String(kEngineVersion)});
        edit.attributes.push_back({String(kContentVersionAttribute), contentVersion});
        String stamped;
        if (!XmlTextPatch::Apply(*text, Span<const XmlTextPatch::ElementEdit>(&edit, 1), stamped, error)) {
            return std::unexpected(Format("'{}': {}", file.View(), error));
        }
        // The file a link names is replaced, not the link
        const auto target = CanonicalPath(file.View());
        if (!target) {
            return std::unexpected(target.error());
        }
        return WriteFileAtomically(*target, stamped);
    }

    void NoteProjectFileWritten(const FileSystem& fileSystem, const Path& written) {
        const Path& project = fileSystem.GetProjectFolder();
        if (project.Empty() || !AbsoluteNormalPath(written).IsUnder(project)) {
            return;
        }
        fileSystem.NoteProjectWrite();
        if (const auto stamped = StampProjectManifest(project); !stamped) {
            LOG_WARNING("The versions of the project '{}' are not recorded: {}", project.View(), stamped.error());
        }
    }

    std::expected<void, String> CheckProjectOpens(const FileSystem& fileSystem, const Path& folder) {
        if (!IsFileOfKind(folder, FileKind::Directory)) {
            return std::unexpected(Format("the project folder '{}' does not exist", folder.View()));
        }
        const Path& open = fileSystem.GetProjectFolder();
        if (!open.Empty()) {
            if (const auto same = IsSameFile(folder.View(), open.View()); same && *same) {
                return std::unexpected(Format("'{}' is the project that is open", folder.View()));
            }
        }
        const auto manifest = ReadProjectManifest(folder);
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        if (auto fits = fileSystem.CheckProjectFolder(folder); !fits) {
            return fits;
        }
        const ProjectContentVersions found = ReadProjectContentVersions(folder, *manifest);
        if (auto notNewer = CheckNotNewer(folder, found); !notNewer) {
            return notNewer;
        }
        if (found.oldest < kContentVersion) {
            if (auto migrates = CheckProjectMigrates(AbsoluteNormalPath(folder)); !migrates) {
                return std::unexpected(Format("{}: {}", OlderContentLine(folder, found.oldest), migrates.error()));
            }
        }
        return {};
    }

    std::expected<void, String> OpenProjectFromCommandLine(FileSystem& fileSystem, const CommandLine& commandLine, const Path& fallbackFolder, ProjectMigrator migrate) {
        const Optional<CommandLineArgument> flag = commandLine.Find(kProjectFlag);
        Path folder = fallbackFolder;
        if (flag) {
            if (!flag->hasValue || flag->value.empty()) {
                return std::unexpected(Format("{} needs a folder: {}=<dir>", kProjectFlag, kProjectFlag));
            }
            folder = Path(flag->value);
        } else if (folder.Empty() || !IsFileOfKind(folder / kProjectManifestFile, FileKind::File)) {
            return {};
        }

        if (!IsFileOfKind(folder, FileKind::Directory)) {
            return std::unexpected(Format("the project folder '{}' does not exist", folder.View()));
        }
        const auto manifest = ReadProjectManifest(folder);
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        WarnOfNewerEngine(folder, *manifest);
        // Asked before the migration: a folder that cannot be a project is not written
        if (auto fits = fileSystem.CheckProjectFolder(folder); !fits) {
            return fits;
        }
        if (auto current = BringContentUpToDate(commandLine, folder, *manifest, migrate); !current) {
            return current;
        }
        if (auto set = fileSystem.SetProjectFolder(folder); !set) {
            return set;
        }
        LOG_INFO("Project '{}': content and editor writes in {}", manifest->_name, fileSystem.GetProjectFolder().View());
        return {};
    }

}  // namespace BECore
