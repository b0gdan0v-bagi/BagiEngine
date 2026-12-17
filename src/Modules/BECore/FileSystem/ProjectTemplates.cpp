#include "ProjectTemplates.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/EngineVersion.h>

namespace BECore {

    namespace {

        constexpr StringView kEmptyManifest = R"(<?xml version="1.0" encoding="UTF-8"?><project/>)";

        bool IsHidden(StringView relativePath) {
            return relativePath.starts_with('.') || relativePath.find("/.") != StringView::npos;
        }

        std::expected<void, String> CheckName(StringView name) {
            const bool oneLine = std::none_of(name.begin(), name.end(), [](char symbol) { return static_cast<uint8_t>(symbol) < 0x20 || symbol == 0x7F; });
            if (!oneLine || name.find_first_not_of(' ') == StringView::npos) {
                return std::unexpected(String("the name of a game is one line of text, not empty"));
            }
            return {};
        }

        /// Whether @p target is there already; an error when something in it would be in the way
        std::expected<bool, String> CheckTarget(const Path& target) {
            if (target.Empty()) {
                return std::unexpected(String("name the folder of the project"));
            }
            const Optional<FileInfo> info = GetFileInfo(target.View());
            if (!info) {
                return false;
            }
            bool empty = info->kind == FileKind::Directory;
            if (empty) {
                const auto walked = WalkDirectory(target.View(), WalkMode::Folder, [&empty](StringView, FileKind) {
                    empty = false;
                    return false;
                });
                if (!walked) {
                    return std::unexpected(walked.error());
                }
            }
            if (!empty) {
                return std::unexpected(Format("'{}' is not an empty folder: a new project goes into a folder of its own", target.View()));
            }
            return true;
        }

        std::expected<void, String> WriteManifest(const Path& target, StringView name, PoolString startScene) {
            XmlDocument document;
            if (!document.LoadFromString(kEmptyManifest)) {
                return std::unexpected(String("the manifest could not be made"));
            }
            pugi::xml_node root = document.GetRoot().GetPugiNode();
            root.append_attribute("name").set_value(String(name).c_str());
            root.append_attribute("startScene").set_value(startScene.CStr());
            root.append_attribute("engineVersion").set_value(kEngineVersion.data());
            root.append_attribute(kContentVersionAttribute.data()).set_value(kContentVersion);
            return WriteFileAtomically((target / kProjectManifestFile).View(), document.ToText());
        }

        std::expected<void, String> CopyTemplate(const Path& templateFolder, const Path& target, StringView name, PoolString startScene) {
            // Listed before the first write: a target inside the template would otherwise be copied into itself
            Vector<String> files;
            const auto walked = WalkDirectory(templateFolder.View(), WalkMode::Tree, [&files](StringView relativePath, FileKind kind) {
                if (kind != FileKind::Directory && relativePath != kProjectManifestFile && !IsHidden(relativePath)) {
                    files.emplace_back(relativePath);
                }
                return true;
            });
            if (!walked) {
                return std::unexpected(walked.error());
            }
            if (auto made = CreateDirectories(target.View()); !made) {
                return made;
            }
            for (const String& file : files) {
                const Path copy = target / file;
                if (auto made = CreateDirectories(copy.Parent().View()); !made) {
                    return made;
                }
                if (auto copied = CopyFileTo((templateFolder / file).View(), copy.View()); !copied) {
                    return copied;
                }
            }
            // A template cannot carry the JSON files (its dot names are not copied) and the notes are one text for all templates; one a template does have stays the template's
            for (const ProjectAgentFile& agentFile : kProjectAgentFiles) {
                if (std::any_of(files.begin(), files.end(), [&agentFile](const String& file) { return StringView(file) == agentFile.path; })) {
                    continue;
                }
                const Path file = target / agentFile.path;
                if (auto made = CreateDirectories(file.Parent().View()); !made) {
                    return made;
                }
                if (auto written = WriteFileAtomically(file.View(), agentFile.text); !written) {
                    return written;
                }
            }
            return WriteManifest(target, name, startScene);
        }

        /// Takes back what a failed copy left: all that is in @p target is its own, since it was new or empty
        void RemoveCopy(const Path& target, bool keepFolder) {
            Vector<Path> entries;
            if (keepFolder) {
                const auto walked = WalkDirectory(target.View(), WalkMode::Folder, [&entries, &target](StringView relativePath, FileKind) {
                    entries.push_back(target / relativePath);
                    return true;
                });
                if (!walked) {
                    LOG_WARNING("The half made project '{}' stays: {}", target.View(), walked.error());
                }
            } else if (GetFileInfo(target.View())) {
                entries.push_back(target);
            }
            for (const Path& entry : entries) {
                if (const auto removed = RemoveTree(entry.View()); !removed) {
                    LOG_WARNING("'{}' of a half made project stays: {}", entry.View(), removed.error());
                }
            }
        }

    }  // namespace

    Vector<Path> ProjectTemplateFolders(const FileSystem& fileSystem) {
        Vector<Path> folders;
        for (const Path& root : fileSystem.GetContentRoots()) {
            if (root == fileSystem.GetProjectFolder()) {
                continue;
            }
            Path folder = root / kProjectTemplatesFolder;
            if (const auto info = GetFileInfo(folder.View()); info && info->kind == FileKind::Directory) {
                folders.push_back(std::move(folder));
            }
        }
        return folders;
    }

    Vector<ProjectTemplate> ListProjectTemplates(const Path& folder) {
        Vector<ProjectTemplate> templates;
        const Optional<FileInfo> info = GetFileInfo(folder.View());
        if (!info || info->kind != FileKind::Directory) {
            return templates;
        }
        const auto walked = WalkDirectory(folder.View(), WalkMode::Folder, [&folder, &templates](StringView id, FileKind kind) {
            if (kind != FileKind::Directory || IsHidden(id)) {
                return true;
            }
            const Path templateFolder = folder / id;
            auto manifest = ReadProjectManifest(templateFolder);
            if (!manifest) {
                LOG_WARNING("A template is left out: {}", manifest.error());
                return true;
            }
            templates.push_back({PoolString::Intern(id), std::move(manifest->_name), std::move(manifest->_description), templateFolder});
            return true;
        });
        if (!walked) {
            LOG_WARNING("The templates of '{}' are unknown: {}", folder.View(), walked.error());
        }
        std::sort(templates.begin(), templates.end(), [](const ProjectTemplate& a, const ProjectTemplate& b) { return a.id.ToStringView() < b.id.ToStringView(); });
        return templates;
    }

    std::expected<void, String> CreateProjectFromTemplate(const Path& templateFolder, const Path& target, StringView name) {
        const auto manifest = ReadProjectManifest(templateFolder);
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        if (auto named = CheckName(name); !named) {
            return named;
        }
        const auto existed = CheckTarget(target);
        if (!existed) {
            return std::unexpected(existed.error());
        }
        auto copied = CopyTemplate(templateFolder, target, name, manifest->_startScene);
        if (!copied) {
            RemoveCopy(target, *existed);
            return std::unexpected(Format("cannot make the project in '{}': {}", target.View(), copied.error()));
        }
        return {};
    }

}  // namespace BECore
