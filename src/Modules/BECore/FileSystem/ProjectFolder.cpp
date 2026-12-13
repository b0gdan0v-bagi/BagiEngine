#include "ProjectFolder.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Generated/ProjectFolder.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kManifestElement = "project";

        bool IsFileOfKind(const Path& path, FileKind kind) {
            const Optional<FileInfo> info = GetFileInfo(path.View());
            return info.has_value() && info->kind == kind;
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
        if (!root || StringView(root.GetPugiNode().name()) != kManifestElement) {
            return std::unexpected(Format("'{}': the root element must be <{}>", file.View(), kManifestElement));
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
            return std::unexpected(Format("'{}': <{}> needs the attributes name and startScene, neither empty", file.View(), kManifestElement));
        }
        return manifest;
    }

    std::expected<void, String> OpenProjectFromCommandLine(FileSystem& fileSystem, const CommandLine& commandLine, const Path& fallbackFolder) {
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
        if (auto set = fileSystem.SetProjectFolder(folder); !set) {
            return set;
        }
        LOG_INFO("Project '{}': content and editor writes in {}", manifest->_name, fileSystem.GetProjectFolder().View());
        return {};
    }

}  // namespace BECore
