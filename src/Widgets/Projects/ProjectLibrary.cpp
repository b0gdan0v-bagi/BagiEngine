#include "ProjectLibrary.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>

namespace BECore {

    namespace {

        constexpr StringView kBadSuffix = ".bad";
        constexpr size_t kMaxFileBytes = 4 * 1024 * 1024;
        constexpr int kWriteIndent = 2;
        constexpr StringView kByteOrderMark = "\xEF\xBB\xBF";

        struct Row {
            Path folder;
            Optional<ProjectOrigin> origin;
            JsonMemberMap extra;
            JsonMemberMap originExtra;
        };

        struct Store {
            Vector<Row> rows;
            JsonMemberMap extra;
            /// Something of the file was not read, so a write has to keep the file itself
            bool bad = false;
        };

        /// @p folder as it is kept and compared
        Path Normalized(const Path& folder) {
            const Path normal = folder.LexicallyNormal();
            StringView text = normal.View();
            while (text.size() > 1 && text.ends_with('/')) {
                text.remove_suffix(1);
            }
            return Path(text);
        }

        bool IsProject(const Path& folder) {
            const Optional<FileInfo> info = GetFileInfo((folder / kProjectManifestFile).View());
            return info && info->kind == FileKind::File;
        }

        Optional<ProjectOrigin> ReadOrigin(JsonView object, JsonMemberMap& extra) {
            const Optional<String> project = object.IsObject() ? GetParamString(object, "project") : std::nullopt;
            const Optional<int64_t> build = object.IsObject() ? GetParamInt(object, "build") : std::nullopt;
            const Optional<String> sha256 = object.IsObject() ? GetParamString(object, "sha256") : std::nullopt;
            const Optional<String> machine = object.IsObject() ? GetParamString(object, "machine") : std::nullopt;
            const Optional<String> madeAt = object.IsObject() ? GetParamString(object, "madeAt") : std::nullopt;
            if (!project || !build || !sha256 || !machine || !madeAt) {
                return std::nullopt;
            }
            extra.Assign(object, {"project", "build", "sha256", "machine", "madeAt"});
            return ProjectOrigin{*project, *build, *sha256, *machine, *madeAt};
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
                row.folder = Normalized(Path(StringView(*folder)));
                row.extra.Assign(item, {"folder", "origin"});
                if (const Optional<JsonView> origin = FindParam(item, "origin")) {
                    row.origin = ReadOrigin(*origin, row.originExtra);
                    store.bad = store.bad || !row.origin;
                }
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
                    if (row.origin) {
                        JsonMemberMap origin = row.originExtra;
                        origin.SetWith("project", [&row](JsonWriter& value) { value.Value(StringView(row.origin->project)); });
                        origin.SetWith("build", [&row](JsonWriter& value) { value.Value(row.origin->build); });
                        origin.SetWith("sha256", [&row](JsonWriter& value) { value.Value(StringView(row.origin->sha256)); });
                        origin.SetWith("machine", [&row](JsonWriter& value) { value.Value(StringView(row.origin->machine)); });
                        origin.SetWith("madeAt", [&row](JsonWriter& value) { value.Value(StringView(row.origin->madeAt)); });
                        project.SetWith("origin", [&origin](JsonWriter& value) { origin.Write(value); });
                    }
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

        LibraryProject Described(const Path& folder, Optional<ProjectOrigin> origin) {
            const auto manifest = ReadProjectManifest(folder);
            String name = manifest ? manifest->_name : String(PathFilename(folder.View()));
            return {std::move(name), folder, std::move(origin)};
        }

    }  // namespace

    Vector<LibraryProject> ProjectLibrary::List() const {
        Vector<LibraryProject> projects;
        const auto listed = [&projects](const Path& folder) { return std::any_of(projects.begin(), projects.end(), [&folder](const LibraryProject& project) { return project.folder == folder; }); };
        if (auto store = ReadStore(_userDirectory)) {
            for (Row& row : store->rows) {
                if (IsProject(row.folder) && !listed(row.folder)) {
                    projects.push_back(Described(row.folder, std::move(row.origin)));
                }
            }
        } else {
            LOG_WARNING("Projects: {}", store.error());
        }

        const size_t recorded = projects.size();
        if (!_projectsFolder.Empty()) {
            const Path base = Normalized(_projectsFolder);
            // No projects folder yet is no project in it
            static_cast<void>(WalkDirectory(base.View(), WalkMode::Folder, [&](StringView name, FileKind kind) {
                // A dot folder is not a project yet: a download that was cut leaves one
                if (kind == FileKind::Directory && !name.starts_with('.')) {
                    const Path folder = base / name;
                    if (IsProject(folder) && !listed(folder)) {
                        projects.push_back(Described(folder, std::nullopt));
                    }
                }
                return true;
            }));
        }
        std::sort(projects.begin() + recorded, projects.end(), [](const LibraryProject& left, const LibraryProject& right) { return left.name < right.name; });
        return projects;
    }

    Optional<Path> ProjectLibrary::FindBuild(int64_t build) const {
        const auto store = ReadStore(_userDirectory);
        if (!store) {
            return std::nullopt;
        }
        for (const Row& row : store->rows) {
            if (row.origin && row.origin->build == build && IsProject(row.folder)) {
                return row.folder;
            }
        }
        return std::nullopt;
    }

    std::expected<void, String> ProjectLibrary::RecordOpened(const Path& folder) {
        return Record(folder, std::nullopt);
    }

    std::expected<void, String> ProjectLibrary::RecordFetched(const Path& folder, ProjectOrigin origin) {
        return Record(folder, std::move(origin));
    }

    std::expected<void, String> ProjectLibrary::Record(const Path& folder, Optional<ProjectOrigin> origin) {
        if (_userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the list of projects in"));
        }
        auto store = ReadStore(_userDirectory);
        if (!store) {
            return std::unexpected(std::move(store.error()));
        }
        Row row;
        row.folder = Normalized(folder);
        const auto found = std::find_if(store->rows.begin(), store->rows.end(), [&row](const Row& kept) { return kept.folder == row.folder; });
        if (found != store->rows.end()) {
            row = std::move(*found);
            store->rows.erase(found);
        }
        if (origin) {
            row.origin = std::move(origin);
            row.originExtra.Clear();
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

}  // namespace BECore
