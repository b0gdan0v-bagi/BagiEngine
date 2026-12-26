#include "ProjectLibrary.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Projects/ProjectFolders.h>

namespace BECore {

    namespace {

        constexpr StringView kBadSuffix = ".bad";
        constexpr size_t kMaxFileBytes = 4 * 1024 * 1024;
        constexpr int kWriteIndent = 2;
        constexpr StringView kByteOrderMark = "\xEF\xBB\xBF";

        struct Row {
            Path folder;
            JsonMemberMap extra;
        };

        struct Store {
            Vector<Row> rows;
            JsonMemberMap extra;
            /// Something of the file was not read, so a write has to keep the file itself
            bool bad = false;
        };

        bool IsProject(const Path& folder) {
            const Optional<FileInfo> info = GetFileInfo((folder / kProjectManifestFile).View());
            return info && info->kind == FileKind::File;
        }

        /// The store @p text holds; `bad` for whatever of it is not understood
        Store ParseStore(StringView text) {
            Store store;
            if (text.starts_with(kByteOrderMark)) {
                text.remove_prefix(kByteOrderMark.size());
            }
            JsonTape tape;
            const bool parsed = tape.Parse(text).has_value();
            const JsonView root(tape, 0);
            if (!parsed || !root.IsObject()) {
                store.bad = true;
                return store;
            }
            store.extra.Assign(root, {"projects"});
            const Optional<JsonView> projects = FindParam(root, "projects");
            if (!projects) {
                return store;
            }
            store.bad = !projects->IsArray();
            for (const JsonView item : projects->Items()) {
                const Optional<String> folder = item.IsObject() ? GetParamString(item, "folder") : std::nullopt;
                if (!folder || !PathIsAbsolute(*folder)) {
                    store.bad = true;
                    continue;
                }
                Row& row = store.rows.emplace_back();
                row.folder = ComparableFolder(Path(StringView(*folder)));
                row.extra.Assign(item, {"folder"});
            }
            return store;
        }

        /// An error only for a file that is there and cannot be read: it is then neither used nor replaced
        std::expected<Store, String> ReadStore(const Path& userDirectory) {
            if (userDirectory.Empty()) {
                return Store{};
            }
            const Path file = userDirectory / kProjectLibraryFile;
            const Optional<FileInfo> info = GetFileInfo(file.View());
            if (!info) {
                return Store{};
            }
            Store store;
            if (info->size > kMaxFileBytes) {
                store.bad = true;
            } else {
                const auto text = ReadTextFile(file.View(), kMaxFileBytes);
                if (!text) {
                    return std::unexpected(Format("{} cannot be read: {}", kProjectLibraryFile, text.error()));
                }
                store = ParseStore(*text);
            }
            if (store.bad) {
                LOG_WARNING("Projects: '{}' is not read whole", file.View());
            }
            return store;
        }

        String WriteStore(const Store& store) {
            JsonMemberMap members = store.extra;
            members.SetWith("projects", [&store](JsonWriter& writer) {
                writer.BeginArray();
                for (const Row& row : store.rows) {
                    JsonMemberMap project = row.extra;
                    project.SetWith("folder", [&row](JsonWriter& value) { value.Value(row.folder.View()); });
                    project.Write(writer);
                }
                writer.EndArray();
            });
            String text;
            JsonWriter writer(text, kWriteIndent);
            members.Write(writer);
            text += '\n';
            return text;
        }

        LibraryProject Described(const Path& folder) {
            const auto manifest = ReadProjectManifest(folder);
            String name = manifest ? manifest->_name : String(PathFilename(folder.View()));
            return {std::move(name), folder, ReadProjectBuildRecord(folder)};
        }

    }  // namespace

    ProjectLibrary MakeEditorProjectLibrary() {
        // With no window there is no editor of a person, so their own folder is left alone
        const bool windowed = CoreManager::IsInstanceCreated() && CoreManager::GetMainWindow();
        return ProjectLibrary(windowed ? EditorUserDirectory() : Path(), DocumentsProjectsFolder());
    }

    Optional<Path> FindBuildFolder(const Vector<LibraryProject>& projects, int64_t build) {
        const auto found = std::find_if(projects.begin(), projects.end(), [build](const LibraryProject& project) { return project.record && project.record->build == build; });
        return found != projects.end() ? Optional<Path>(found->folder) : std::nullopt;
    }

    Vector<LibraryProject> ProjectLibrary::List() const {
        Vector<LibraryProject> projects;
        const auto listed = [&projects](const Path& folder) { return std::any_of(projects.begin(), projects.end(), [&folder](const LibraryProject& project) { return project.folder == folder; }); };
        if (auto store = ReadStore(_userDirectory)) {
            for (const Row& row : store->rows) {
                if (IsProject(row.folder) && !listed(row.folder)) {
                    projects.push_back(Described(row.folder));
                }
            }
        } else {
            LOG_WARNING("Projects: {}", store.error());
        }

        const size_t recorded = projects.size();
        if (!_projectsFolder.Empty()) {
            const Path base = ComparableFolder(_projectsFolder);
            // No projects folder yet is no project in it
            static_cast<void>(WalkDirectory(base.View(), WalkMode::Folder, [&](StringView name, FileKind kind) {
                // A dot folder is not a project yet: a download that was cut leaves one
                if (kind == FileKind::Directory && !name.starts_with('.')) {
                    const Path folder = base / name;
                    if (IsProject(folder) && !listed(folder)) {
                        projects.push_back(Described(folder));
                    }
                }
                return true;
            }));
        }
        std::sort(projects.begin() + recorded, projects.end(), [](const LibraryProject& left, const LibraryProject& right) { return left.name < right.name; });
        return projects;
    }

    std::expected<void, String> ProjectLibrary::RecordOpened(const Path& folder) {
        if (_userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the list of projects in"));
        }
        auto store = ReadStore(_userDirectory);
        if (!store) {
            return std::unexpected(std::move(store.error()));
        }
        Row row;
        row.folder = ComparableFolder(folder);
        const auto found = std::find_if(store->rows.begin(), store->rows.end(), [&row](const Row& kept) { return kept.folder == row.folder; });
        if (found != store->rows.end()) {
            row = std::move(*found);
            store->rows.erase(found);
        }
        store->rows.insert(store->rows.begin(), std::move(row));

        const Path file = _userDirectory / kProjectLibraryFile;
        if (store->bad) {
            if (const auto moved = RenameFile(file.View(), Format("{}{}", file.View(), kBadSuffix)); !moved) {
                return std::unexpected(Format("{} is not read whole and could not be put aside: {}", kProjectLibraryFile, moved.error()));
            }
        }
        return WriteFileAtomically(file.View(), WriteStore(*store));
    }

    std::expected<void, String> ProjectLibrary::RecordBuild(const Path& folder, const ProjectBuildRecord& record) {
        if (auto written = WriteProjectBuildRecord(folder, record); !written) {
            return written;
        }
        return RecordOpened(folder);
    }

}  // namespace BECore
