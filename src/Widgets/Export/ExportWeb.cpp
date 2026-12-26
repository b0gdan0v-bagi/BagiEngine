#include "ExportWeb.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/Sha256.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr StringView kPlayerFolder = "web-player";
        constexpr StringView kPageFolder = "page";
        constexpr StringView kPlayerConfig = "ApplicationConfig.xml";
        constexpr StringView kProjectConfig = "config/ApplicationConfig.xml";

        constexpr StringView kIndexPage = "index.html";
        constexpr StringView kPageManifest = "manifest.json";
        constexpr StringView kCompressedSuffixes[] = {".gz", ".br"};
        constexpr StringView kIconsPrefix = "icons/";
        constexpr StringView kTitleStart = "<title>";
        constexpr StringView kTitleEnd = "</title>";

        constexpr StringView kPackIndex = "project.json";
        constexpr StringView kPackData = "project.data";
        /// `PACK_FORMAT` of the script, `kFormat` of `web/project_pack.js`
        constexpr int kPackFormat = 1;
        // BE_WEB_STREAMED_INDEX of cmake/BagiWeb.cmake
        constexpr StringView kPackStreamedIndex = "/bagi/streamed/index.xml";

        constexpr StringView kZipSuffix = "-web.zip";
        /// Below the partial folder: the page is put together there, so that the zip is made of the page alone
        constexpr StringView kAssembledFolder = ".page";
        /// What a copy or a hash reads at once, and so how late a cancel may be seen
        constexpr size_t kChunkBytes = size_t{1024} * 1024;
        constexpr int kManifestIndent = 2;

        /// The text of @p page with its first title element holding @p title; nothing for a page with no title element
        Optional<String> WithTitle(StringView page, StringView title) {
            const size_t start = page.find(kTitleStart);
            if (start == StringView::npos) {
                return {};
            }
            const size_t text = start + kTitleStart.size();
            const size_t end = page.find(kTitleEnd, text);
            if (end == StringView::npos) {
                return {};
            }
            String result(page.data(), text);
            result += EscapeMarkup(title);
            result.append(page.data() + end, page.size() - end);
            return result;
        }

        /// The `files` object of the text of a page's manifest.json, which has to parse
        Optional<JsonView> FindListedFiles(const JsonTape& tape) {
            const Optional<JsonView> files = JsonView(tape, 0).Find("files");
            return files && files->IsObject() ? files : Optional<JsonView>{};
        }

        /// The two files of the player's page that the export rewrites
        ExportOutcome ReadPlayerPage(ExportWebPlan& plan) {
            const Path manifest = plan.page / kPageManifest;
            auto text = ReadTextFile(manifest);
            if (!text) {
                return std::unexpected(text.error());
            }
            JsonTape tape;
            if (!tape.Parse(StringView(text->data(), text->size())) || !FindListedFiles(tape)) {
                return std::unexpected(Format("'{}' lists no files of a page", manifest.View()));
            }
            plan.pageManifest = eastl::move(*text);

            const Path index = plan.page / kIndexPage;
            const auto page = ReadTextFile(index);
            if (!page) {
                return std::unexpected(page.error());
            }
            Optional<String> titled = WithTitle(StringView(page->data(), page->size()), StringView(plan.app.name.data(), plan.app.name.size()));
            if (!titled) {
                return std::unexpected(Format("'{}' has no <title>", index.View()));
            }
            plan.index = eastl::move(*titled);
            return {};
        }

        /// One file of project.data: the bytes of @p source, or @p text when it is set
        struct PackFile {
            /// As the page's file system names it
            String path;
            Path source;
            const String* text = nullptr;
        };

        /// What the pack takes of the project: the manifest, `config/` and `assets/`, without the streamed folders, which lie beside the page
        std::expected<Vector<PackFile>, String> ListPack(const ExportWebPlan& plan) {
            const Path& project = plan.project.folder;
            Vector<PackFile> files;
            const auto add = [&files](StringView relative, const Path& source, const String* text) { files.push_back(PackFile{Format("{}/{}", kExportPackRoot, relative), source, text}); };
            add(kProjectManifestFile, project / kProjectManifestFile, nullptr);
            for (const StringView mount : kExportContentMounts) {
                const Path folder = project / mount;
                if (!IsDirectory(folder.View())) {
                    continue;
                }
                const size_t first = files.size();
                const auto walked = WalkExportContent(folder, [&](const Path& below, FileKind kind) -> ExportOutcome {
                    const StringView name = below.View();
                    if (kind == FileKind::Directory || name == kExportStreamedName || PathIsUnder(name, kExportStreamedName)) {
                        return {};
                    }
                    if (kind != FileKind::File) {
                        return std::unexpected(Format("'{}' cannot be read: is it a link that leads nowhere?", (folder / below).View()));
                    }
                    const StringView extension = PathExtension(name);
                    if (eastl::find(eastl::begin(kExportShaderSources), eastl::end(kExportShaderSources), extension) != eastl::end(kExportShaderSources)) {
                        return {};
                    }
                    const String relative = Format("{}/{}", mount, name);
                    const bool isConfig = plan.applicationConfig && StringView(relative.data(), relative.size()) == kProjectConfig;
                    add(StringView(relative.data(), relative.size()), folder / below, isConfig ? &*plan.applicationConfig : nullptr);
                    return {};
                });
                if (!walked) {
                    return std::unexpected(walked.error());
                }
                eastl::sort(files.begin() + first, files.end(), [](const PackFile& left, const PackFile& right) { return left.path < right.path; });
            }
            if (!plan.streamed.index.empty()) {
                files.push_back(PackFile{String(kPackStreamedIndex.data(), kPackStreamedIndex.size()), {}, &plan.streamed.index});
            }
            return files;
        }

        /// A file of manifest.json: the player's own entry as it is, or the size and digest of a file the export wrote
        struct ListedFile {
            String name;
            StringView kept;
            uint64_t size = 0;
            String sha256;
        };

        /// The steps of one run of a plan
        class WebExport {
        public:
            WebExport(const ExportWebPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel)
                : _plan(plan), _run(plan.output, log, runTool, cancel), _page(_run.GetPartial() / kAssembledFolder) {
                _chunk.resize(kChunkBytes);
            }

            int Run() {
                return _run.Finish(Make());
            }

        private:
            ExportOutcome Make() {
                _run.Step(1, "copy");
                if (auto opened = _run.OpenPartial(Format("{}\n", kIndexPage)); !opened) {
                    return opened;
                }
                if (auto copied = CopyPage(); !copied) {
                    return copied;
                }

                _run.Step(2, "pack");
                if (auto filled = Fill(); !filled) {
                    return filled;
                }
                // The folders the engine makes are closed to other users, and a server may run as one
                const StringView readable[] = {kExportChmod, "-R", "a+rX", _run.GetPartial().View()};
                if (auto done = _run.RequireTool(readable); !done) {
                    return done;
                }

                _run.Step(3, "zip");
                const Path archive = _run.GetPartial() / Format("{}{}", _plan.project.name, kZipSuffix);
                // Without `--keepParent`, so index.html is at the root of the zip; without a Mac's metadata, which a host would serve as files
                const StringView zip[] = {kExportDitto, "-c", "-k", "--norsrc", "--noextattr", _page.View(), archive.View()};
                if (auto zipped = _run.RequireTool(zip); !zipped) {
                    return zipped;
                }
                if (auto moved = MoveUp(); !moved) {
                    return moved;
                }
                return _run.ReplaceOutput();
            }

            /// The player's page, whole
            ExportOutcome CopyPage() {
                struct Entry {
                    String name;
                    FileKind kind = FileKind::Other;
                };
                Vector<Entry> entries;
                const auto walked = WalkDirectory(_plan.page.View(), WalkMode::Tree, [&entries](StringView name, FileKind kind) {
                    entries.push_back(Entry{String(name.data(), name.size()), kind});
                    return true;
                });
                if (!walked) {
                    return walked;
                }
                if (auto made = CreateDirectories(_page.View()); !made) {
                    return made;
                }
                for (const Entry& entry : entries) {
                    const Path target = _page / entry.name;
                    if (auto made = CreateDirectories((entry.kind == FileKind::Directory ? target : target.Parent()).View()); !made) {
                        return made;
                    }
                    if (entry.kind == FileKind::Directory) {
                        continue;
                    }
                    if (auto copied = _run.Copy(_plan.page / entry.name, target); !copied) {
                        return copied;
                    }
                }
                return {};
            }

            /// Turns the copy of the player's page into the project's
            ExportOutcome Fill() {
                auto written = WriteExportWebApp(_plan.app, _page);
                if (!written) {
                    return std::unexpected(written.error());
                }
                Vector<String> changed = eastl::move(*written);
                if (auto packed = WritePack(); !packed) {
                    return packed;
                }
                changed.emplace_back(kPackIndex.data(), kPackIndex.size());
                changed.emplace_back(kPackData.data(), kPackData.size());
                if (auto published = PublishStreamed(changed); !published) {
                    return published;
                }
                if (auto titled = _run.WriteText(_page / kIndexPage, StringView(_plan.index.data(), _plan.index.size())); !titled) {
                    return titled;
                }
                changed.emplace_back(kIndexPage.data(), kIndexPage.size());
                // A compressed copy of the old page would be served in its place
                for (const StringView suffix : kCompressedSuffixes) {
                    const Path copy = _page / Format("{}{}", kIndexPage, suffix);
                    if (GetFileInfo(copy)) {
                        if (auto removed = RemoveFile(copy.View()); !removed) {
                            return removed;
                        }
                    }
                }
                return WriteManifest(changed);
            }

            /// Reads @p file piece by piece into @p take; the number of bytes read
            std::expected<uint64_t, String> ReadInPieces(const Path& file, FunctionRef<ExportOutcome(Span<const uint8_t>)> take) {
                auto source = File::Open(file, FileMode::Read);
                if (!source) {
                    return std::unexpected(source.error());
                }
                uint64_t total = 0;
                while (true) {
                    if (auto checked = _run.Checkpoint(); !checked) {
                        return std::unexpected(checked.error());
                    }
                    const auto read = source->Read(_chunk.data(), _chunk.size());
                    if (!read) {
                        return std::unexpected(Format("'{}': {}", file.View(), read.error()));
                    }
                    if (*read == 0) {
                        return total;
                    }
                    if (auto taken = take(Span<const uint8_t>(_chunk.data(), *read)); !taken) {
                        return std::unexpected(taken.error());
                    }
                    total += *read;
                }
            }

            /// project.data, its files end to end, and project.json, which says where each begins by the sizes before it
            ExportOutcome WritePack() {
                const auto files = ListPack(_plan);
                if (!files) {
                    return std::unexpected(files.error());
                }
                auto data = File::Open(_page / kPackData, FileMode::Write);
                if (!data) {
                    return std::unexpected(data.error());
                }
                String index;
                JsonWriter writer(index);
                writer.BeginObject();
                writer.Key("files");
                writer.BeginArray();
                for (const PackFile& file : *files) {
                    if (auto checked = _run.Checkpoint(); !checked) {
                        return checked;
                    }
                    uint64_t size = 0;
                    if (file.text != nullptr) {
                        if (auto written = data->Write(StringView(file.text->data(), file.text->size())); !written) {
                            return written;
                        }
                        size = file.text->size();
                    } else {
                        const auto copied = ReadInPieces(file.source, [&data](Span<const uint8_t> piece) { return data->Write(piece.data(), piece.size()); });
                        if (!copied) {
                            return std::unexpected(copied.error());
                        }
                        size = *copied;
                    }
                    writer.BeginObject();
                    writer.Member("path", file.path);
                    writer.Member("size", size);
                    writer.EndObject();
                }
                writer.EndArray();
                writer.Member("format", kPackFormat);
                writer.Member("name", _plan.project.title);
                writer.EndObject();
                index.push_back('\n');
                if (auto closed = data->Close(); !closed) {
                    return closed;
                }
                return _run.WriteText(_page / kPackIndex, StringView(index.data(), index.size()));
            }

            ExportOutcome PublishStreamed(Vector<String>& changed) {
                for (const ExportStreamedFile& file : _plan.streamed.files) {
                    const String name = Format("{}/{}", kExportStreamedFolder, file.path);
                    const Path target = _page / name;
                    if (auto made = CreateDirectories(target.Parent().View()); !made) {
                        return made;
                    }
                    if (auto copied = _run.Copy(_plan.project.folder / file.path, target); !copied) {
                        return copied;
                    }
                    changed.push_back(name);
                }
                return {};
            }

            std::expected<ListedFile, String> Describe(const String& name) {
                Sha256Hasher hasher;
                const auto size = ReadInPieces(_page / name, [&hasher](Span<const uint8_t> piece) -> ExportOutcome {
                    hasher.Update(piece);
                    return {};
                });
                if (!size) {
                    return std::unexpected(size.error());
                }
                ListedFile file{name, {}, *size, {}};
                for (const uint8_t byte : hasher.Finish()) {
                    file.sha256 += Format("{:02x}", byte);
                }
                return file;
            }

            /// The player's manifest.json with the files of the project's page: its own icons are gone, what was written is listed anew
            ExportOutcome WriteManifest(const Vector<String>& changed) {
                JsonTape tape;
                const Optional<JsonView> listed = tape.Parse(StringView(_plan.pageManifest.data(), _plan.pageManifest.size())) ? FindListedFiles(tape) : Optional<JsonView>{};
                if (!listed) {
                    return std::unexpected(String("the player's manifest.json lists no files"));
                }
                Vector<ListedFile> files;
                String name;
                for (const JsonMember member : listed->Members()) {
                    (void)member.key.ReadText(name);
                    const StringView text(name.data(), name.size());
                    if (!text.starts_with(kIconsPrefix) && eastl::find(changed.begin(), changed.end(), name) == changed.end()) {
                        files.push_back(ListedFile{name, member.value.Raw(), 0, {}});
                    }
                }
                for (const String& written : changed) {
                    auto file = Describe(written);
                    if (!file) {
                        return std::unexpected(file.error());
                    }
                    files.push_back(eastl::move(*file));
                }
                eastl::sort(files.begin(), files.end(), [](const ListedFile& left, const ListedFile& right) { return left.name < right.name; });

                // The other members stay, and `files` takes its place among them in the order of the keys, as the script writes them
                Vector<Pair<String, StringView>> members;
                for (const JsonMember member : JsonView(tape, 0).Members()) {
                    (void)member.key.ReadText(name);
                    members.emplace_back(name, member.value.Raw());
                }
                eastl::sort(members.begin(), members.end(), [](const auto& left, const auto& right) { return left.first < right.first; });

                String text;
                JsonWriter writer(text, kManifestIndent);
                writer.BeginObject();
                for (const auto& [key, raw] : members) {
                    writer.Key(StringView(key.data(), key.size()));
                    if (key != "files") {
                        writer.Raw(raw);
                        continue;
                    }
                    writer.BeginObject();
                    for (const ListedFile& file : files) {
                        writer.Key(StringView(file.name.data(), file.name.size()));
                        if (!file.kept.empty()) {
                            writer.Raw(file.kept);
                            continue;
                        }
                        writer.BeginObject();
                        writer.Member("sha256", file.sha256);
                        writer.Member("size", file.size);
                        writer.EndObject();
                    }
                    writer.EndObject();
                }
                writer.EndObject();
                text.push_back('\n');
                return _run.WriteText(_page / kPageManifest, StringView(text.data(), text.size()));
            }

            /// Puts the page where the marker and the zip are
            ExportOutcome MoveUp() {
                Vector<String> names;
                const auto walked = WalkDirectory(_page.View(), WalkMode::Folder, [&names](StringView name, FileKind) {
                    names.emplace_back(name.data(), name.size());
                    return true;
                });
                if (!walked) {
                    return walked;
                }
                for (const String& name : names) {
                    if (auto moved = RenameFile((_page / name).View(), (_run.GetPartial() / name).View()); !moved) {
                        return moved;
                    }
                }
                return RemoveTree(_page.View());
            }

            const ExportWebPlan& _plan;
            ExportRun _run;
            Path _page;
            Vector<uint8_t> _chunk;
        };

    }  // namespace

    Optional<Path> FindExportWebPlayer(const Path& package) {
        const Path player = package / kPlayerFolder;
        const Path page = player / kPageFolder;
        if (!IsFileAt(page / kPageManifest) || !IsFileAt(page / kIndexPage) || !IsFileAt(player / kPlayerConfig)) {
            return {};
        }
        return player;
    }

    std::expected<ExportWebPlan, String> PlanExportWeb(const ExportAppRequest& request) {
        auto project = ReadExportProject(request.project);
        if (!project) {
            return std::unexpected(project.error());
        }
        const Path resources = CanonicalOr(WithoutTrailingSeparator(request.package));
        const Optional<PackagedContentRoots> roots = FindPackagedContentRoots(resources);
        if (!roots || !roots->editor) {
            return std::unexpected(Format("'{}' is no package of the editor", resources.View()));
        }
        const Optional<Path> player = FindExportWebPlayer(resources);
        if (!player) {
            return std::unexpected(Format("the package has no web player in '{}'", (resources / kPlayerFolder).View()));
        }

        ExportWebPlan plan;
        plan.project = eastl::move(*project);
        plan.page = *player / kPageFolder;
        auto app = ReadExportWebApp(plan.project.folder, StringView(plan.project.title.data(), plan.project.title.size()));
        if (!app) {
            return std::unexpected(app.error());
        }
        plan.app = eastl::move(*app);
        auto streamed = ReadExportStreamed(plan.project.folder);
        if (!streamed) {
            return std::unexpected(streamed.error());
        }
        plan.streamed = eastl::move(*streamed);
        if (auto read = ReadPlayerPage(plan); !read) {
            return std::unexpected(read.error());
        }
        if (!plan.streamed.files.empty() && GetFileInfo(plan.page / PathParent(kExportStreamedFolder))) {
            return std::unexpected(String("the player page has streamed files of its own, and the project's cannot be published beside them"));
        }
        const Path config = plan.project.folder / kProjectConfig;
        if (IsFileAt(config)) {
            auto rewritten = RewritePlayConfig(config, *player / kPlayerConfig);
            if (!rewritten) {
                return std::unexpected(rewritten.error());
            }
            plan.applicationConfig = eastl::move(*rewritten);
        }
        auto output = ResolveExportOutput(request.output, plan.project.folder / "dist" / Format("{}-web-release", plan.project.name), plan.project.folder, *roots, resources.Parent().Parent(),
                                          request.keyFolder);
        if (!output) {
            return std::unexpected(output.error());
        }
        plan.output = eastl::move(*output);
        return plan;
    }

    int RunExportWeb(const ExportWebPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel) {
        return WebExport(plan, log, runTool, cancel).Run();
    }

}  // namespace BECore
