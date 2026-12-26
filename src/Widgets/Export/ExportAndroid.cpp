#include "ExportAndroid.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Utils/Sha256.h>
#include <EASTL/sort.h>
#include <Widgets/Export/ExportAndroidManifest.h>
#include <Widgets/Export/ExportApkFile.h>
#include <Widgets/Export/ExportSigningKey.h>
#include <Widgets/Export/ExportTouch.h>

namespace BECore {

    namespace {

        // The layout of the ready player (`tools/export/android_player.py`)
        constexpr StringView kPlayerFolder = "android-player";
        constexpr StringView kPlayerInfo = "player.json";
        constexpr uint64_t kPlayerFormat = 1;
        constexpr StringView kApkFolder = "apk";
        constexpr StringView kEngineFolder = "engine";
        constexpr StringView kShaderFolder = "shaders";

        constexpr StringView kManifestEntry = "AndroidManifest.xml";
        constexpr StringView kResourcesEntry = "resources.arsc";
        constexpr StringView kDexEntry = "classes.dex";
        constexpr StringView kNoticesEntry = "assets/THIRD_PARTY_NOTICES.txt";
        constexpr StringView kResourceFolder = "res";
        constexpr StringView kIconPrefix = "res/mipmap-";
        constexpr StringView kIconSuffix = "/ic_launcher.png";

        constexpr StringView kBundleFolder = "assets/bagi/";
        constexpr StringView kBundleIndexFile = "bagi-files.txt";
        constexpr StringView kConfigMount = "config";
        constexpr StringView kShaderConfig = "shaders/";
        constexpr StringView kShaderSourceSuffixes[] = {".slang", ".slangh"};
        constexpr StringView kCookedShaderSuffix = ".shaderbin";
        constexpr StringView kPhoneConfig = "mobile/config";

        constexpr StringView kApkSuffix = ".apk";
        /// What a hash reads at once, and so how late a cancel may be seen
        constexpr size_t kChunkBytes = size_t{1024} * 1024;
        constexpr size_t kShownStampCharacters = 12;
        constexpr double kBytesPerMegabyte = 1024.0 * 1024.0;

        bool IsLauncherIcon(StringView entry) {
            if (!entry.starts_with(kIconPrefix) || !entry.ends_with(kIconSuffix) || entry.size() < kIconPrefix.size() + kIconSuffix.size()) {
                return false;
            }
            return entry.substr(kIconPrefix.size(), entry.size() - kIconPrefix.size() - kIconSuffix.size()).find('/') == StringView::npos;
        }

        /// Every file below @p folder, by its path from there
        std::expected<Vector<String>, String> ListFiles(const Path& folder) {
            Vector<String> files;
            const auto walked = WalkDirectory(folder.View(), WalkMode::Tree, [&files](StringView relative, FileKind kind) {
                if (kind == FileKind::File) {
                    files.emplace_back(relative.data(), relative.size());
                }
                return true;
            });
            if (!walked) {
                return std::unexpected(walked.error());
            }
            return files;
        }

        /// Adds what a package takes of @p folder to @p files as `<prefix>/<path>`, a later one in the place of an earlier one of its name
        std::expected<void, String> AddContent(Map<String, Path>& files, const Path& folder, StringView prefix, bool isConfig) {
            if (!IsDirectory(folder.View())) {
                return {};
            }
            return WalkExportContent(folder, [&](const Path& relative, FileKind kind) -> ExportOutcome {
                if (kind == FileKind::Directory) {
                    return {};
                }
                if (kind != FileKind::File) {
                    return std::unexpected(Format("'{}' cannot be read: is it a link that leads nowhere?", (folder / relative).View()));
                }
                const StringView name = relative.View();
                const StringView extension = PathExtension(name);
                // The phone reads the cooked shaders: it has no compiler for the sources
                if (isConfig && name.starts_with(kShaderConfig) &&
                    eastl::find(eastl::begin(kShaderSourceSuffixes), eastl::end(kShaderSourceSuffixes), extension) != eastl::end(kShaderSourceSuffixes)) {
                    return {};
                }
                files[Format("{}/{}", prefix, name)] = folder / relative;
                return {};
            });
        }

        std::expected<Sha256Digest, String> HashFile(const Path& path, Vector<uint8_t>& chunk, FunctionRef<ExportOutcome()> checkpoint) {
            auto file = File::Open(path, FileMode::Read);
            if (!file) {
                return std::unexpected(file.error());
            }
            Sha256Hasher hasher;
            while (true) {
                if (auto checked = checkpoint(); !checked) {
                    return std::unexpected(checked.error());
                }
                const auto read = file->Read(chunk.data(), chunk.size());
                if (!read) {
                    return std::unexpected(Format("'{}': {}", path.View(), read.error()));
                }
                if (*read == 0) {
                    return hasher.Finish();
                }
                hasher.Update(Span<const uint8_t>(chunk.data(), *read));
            }
        }

        ExportApkEntry TextEntry(StringView name, StringView text) {
            const auto* const bytes = reinterpret_cast<const uint8_t*>(text.data());
            return ExportApkEntry{.name = String(name.data(), name.size()), .bytes = Vector<uint8_t>(bytes, bytes + text.size())};
        }

        /// The steps of one run of a plan
        class AndroidExport {
        public:
            AndroidExport(const ExportAndroidPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel) : _plan(plan), _run(plan.output, log, runTool, cancel) {}

            int Run() {
                return _run.Finish(Make());
            }

        private:
            /// The APK's files: the player's parts, the manifest and the icons being the project's, and the content bundle
            std::expected<Vector<ExportApkEntry>, String> ListEntries(Span<const ExportBundleFile> bundle, const ExportBundleIndex& index) const {
                const Path apk = _plan.player.folder / kApkFolder;
                const auto parts = ListFiles(apk);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                Vector<ExportApkEntry> entries;
                entries.reserve(parts->size() + bundle.size() + 2);
                for (const String& part : *parts) {
                    const StringView name(part.data(), part.size());
                    if (name.starts_with(kBundleFolder)) {
                        continue;
                    }
                    if (name == kManifestEntry) {
                        entries.push_back(ExportApkEntry{.name = part, .bytes = _plan.manifest});
                    } else if (_plan.settings.icon && IsLauncherIcon(name)) {
                        entries.push_back(ExportApkEntry{.name = part, .file = *_plan.settings.icon});
                    } else {
                        entries.push_back(ExportApkEntry{.name = part, .file = apk / name});
                    }
                }
                entries.push_back(TextEntry(Format("{}{}", kBundleFolder, PackageLayout::kMarkerFile), Format("{}\n", _plan.player.target)));
                entries.push_back(TextEntry(Format("{}{}", kBundleFolder, kBundleIndexFile), StringView(index.text.data(), index.text.size())));
                for (const ExportBundleFile& file : bundle) {
                    entries.push_back(ExportApkEntry{.name = Format("{}{}", kBundleFolder, file.name), .file = file.source});
                }
                eastl::sort(entries.begin(), entries.end(), [](const ExportApkEntry& left, const ExportApkEntry& right) { return left.name < right.name; });
                return entries;
            }

            ExportOutcome Make() {
                const String apkName = Format("{}{}", _plan.project.name, kApkSuffix);
                const auto checkpoint = [this] { return _run.Checkpoint(); };

                _run.Step(1, "bundle");
                if (auto opened = _run.OpenPartial(Format("{}\n", apkName)); !opened) {
                    return opened;
                }
                const auto bundle = ListExportAndroidBundle(_plan.player.folder, _plan.project.folder);
                if (!bundle) {
                    return std::unexpected(bundle.error());
                }
                const auto index = MakeExportBundleIndex(StringView(_plan.player.target.data(), _plan.player.target.size()), *bundle, checkpoint);
                if (!index) {
                    return std::unexpected(index.error());
                }
                if (!_plan.withoutTouch.empty()) {
                    String names;
                    for (const String& name : _plan.withoutTouch) {
                        names += names.empty() ? name : Format(", {}", name);
                    }
                    _run.Say(Format("warning: no touch control for {}: on a phone nothing presses or moves them", names));
                }

                _run.Step(2, "key");
                if (auto checked = _run.Checkpoint(); !checked) {
                    return checked;
                }
                const auto made = MakeExportSigningKey(_plan.keyFolder);
                if (!made) {
                    return std::unexpected(made.error());
                }
                _run.Say(*made ? Format("android: made your signing key in {}: keep a copy of this folder: without it no update installs over an app signed with it", _plan.keyFolder.View())
                               : Format("android: signing with your key in {}", _plan.keyFolder.View()));
                const auto key = ExportSigningKey::Load(_plan.keyFolder);
                if (!key) {
                    return std::unexpected(key.error());
                }

                _run.Step(3, "package");
                const auto entries = ListEntries(*bundle, *index);
                if (!entries) {
                    return std::unexpected(entries.error());
                }
                const Path apk = _run.GetPartial() / apkName;
                const auto sign = [&key](Span<const uint8_t> data) { return key->Sign(data); };
                if (auto written = WriteExportApk(apk, *entries, key->GetCertificate(), sign, checkpoint); !written) {
                    return written;
                }
                const auto info = GetFileInfo(apk);
                const ExportAndroidSettings& settings = _plan.settings;
                _run.Say(Format("apk: {} ({:.1f} MB, content {}, {} {} ({}))", (_plan.output / apkName).View(), info ? static_cast<double>(info->size) / kBytesPerMegabyte : 0.0,
                                StringView(index->stamp.data(), index->stamp.size()).substr(0, kShownStampCharacters), settings.package, settings.versionName, settings.versionCode));
                return _run.ReplaceOutput();
            }

            const ExportAndroidPlan& _plan;
            ExportRun _run;
        };

    }  // namespace

    std::expected<ExportAndroidPlayer, String> FindExportAndroidPlayer(const Path& package) {
        ExportAndroidPlayer player;
        player.folder = package / kPlayerFolder;
        const auto broken = [&player](StringView what) { return std::unexpected(Format("the package's Android player in '{}' {}", player.folder.View(), what)); };
        const Path infoFile = player.folder / kPlayerInfo;
        if (!IsFileAt(infoFile)) {
            return std::unexpected(Format("the package has no Android player in '{}'", player.folder.View()));
        }
        const auto text = ReadTextFile(infoFile);
        if (!text) {
            return std::unexpected(text.error());
        }
        JsonTape tape;
        if (!tape.Parse(StringView(text->data(), text->size()))) {
            return broken(Format("has a {} that cannot be read", kPlayerInfo));
        }
        const JsonView info(tape, 0);
        const Optional<JsonView> format = info.Find("format");
        if (!format || format->AsUint64().value_or(0) != kPlayerFormat) {
            return broken("has a layout this editor does not read");
        }
        const auto field = [&info](StringView key) {
            String value;
            if (const Optional<JsonView> found = info.Find(key)) {
                (void)found->ReadText(value);
            }
            return value;
        };
        const String version = field("version");
        if (StringView(version.data(), version.size()) != kEngineVersion) {
            return broken(Format("is of the engine version '{}', this editor of '{}'", version, kEngineVersion));
        }
        player.target = field("target");
        player.abi = field("abi");
        if (player.target.empty() || player.abi.empty()) {
            return broken(Format("has a {} that names no program", kPlayerInfo));
        }

        const Path apk = player.folder / kApkFolder;
        const String library = Format("lib/{}/lib{}.so", player.abi, player.target);
        for (const StringView entry : {kManifestEntry, kResourcesEntry, kDexEntry, kNoticesEntry, StringView(library.data(), library.size())}) {
            if (!IsFileAt(apk / entry)) {
                return broken(Format("has no {}/{}", kApkFolder, entry));
            }
        }
        const Path config = player.folder / kEngineFolder / kConfigMount;
        const Path shaders = player.folder / kShaderFolder;
        for (const Path* folder : {&config, &shaders}) {
            if (!IsDirectory(folder->View())) {
                return broken(Format("has no '{}'", folder->View()));
            }
        }
        const auto resources = ListFiles(apk / kResourceFolder);
        const auto isIcon = [](const String& file) {
            const String entry = Format("{}/{}", kResourceFolder, file);
            return IsLauncherIcon(StringView(entry.data(), entry.size()));
        };
        if (!resources || eastl::find_if(resources->begin(), resources->end(), isIcon) == resources->end()) {
            return broken("has no launcher icon");
        }
        return player;
    }

    std::expected<Vector<ExportBundleFile>, String> ListExportAndroidBundle(const Path& player, const Path& project) {
        const Path engine = player / kEngineFolder;
        const String content(PackageLayout::kContentFolder.data(), PackageLayout::kContentFolder.size());
        const String engineContent = Format("{}/{}", content, PackageLayout::kEngineFolder);
        const String appContent = Format("{}/{}", content, PackageLayout::kAppFolder);

        Map<String, Path> files;
        for (const StringView mount : kExportContentMounts) {
            const bool isConfig = mount == kConfigMount;
            if (auto added = AddContent(files, engine / mount, Format("{}/{}", engineContent, mount), isConfig); !added) {
                return std::unexpected(added.error());
            }
            if (auto added = AddContent(files, project / mount, Format("{}/{}", appContent, mount), isConfig); !added) {
                return std::unexpected(added.error());
            }
        }
        if (IsFileAt(project / kProjectManifestFile)) {
            files[Format("{}/{}", appContent, kProjectManifestFile)] = project / kProjectManifestFile;
        }
        const Path shaders = player / kShaderFolder;
        const auto cooked = ListFiles(shaders);
        if (!cooked) {
            return std::unexpected(cooked.error());
        }
        for (const String& name : *cooked) {
            if (StringView(name.data(), name.size()).ends_with(kCookedShaderSuffix)) {
                files[Format("{}/{}/{}{}", engineContent, kConfigMount, kShaderConfig, name)] = shaders / name;
            }
        }
        const String phone = Format("{}/{}/{}", content, PackageLayout::kPlatformFolder, kConfigMount);
        if (auto added = AddContent(files, engine / kPhoneConfig, StringView(phone.data(), phone.size()), false); !added) {
            return std::unexpected(added.error());
        }

        Vector<ExportBundleFile> result;
        result.reserve(files.size());
        for (const auto& [name, source] : files) {
            result.push_back(ExportBundleFile{name, source});
        }
        return result;
    }

    std::expected<ExportBundleIndex, String> MakeExportBundleIndex(StringView target, Span<const ExportBundleFile> files, FunctionRef<ExportOutcome()> checkpoint) {
        Sha256Hasher stamp;
        String names;
        const auto add = [&stamp, &names](StringView name, const Sha256Digest& digest) {
            constexpr uint8_t kEnd[] = {0};
            stamp.Update(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(name.data()), name.size()));
            stamp.Update(kEnd);
            stamp.Update(digest);
            names.append(name.data(), name.size());
            names.push_back('\n');
        };
        const String marker = Format("{}\n", target);
        add(PackageLayout::kMarkerFile, Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(marker.data()), marker.size())));

        Vector<uint8_t> chunk(kChunkBytes);
        for (const ExportBundleFile& file : files) {
            const auto digest = HashFile(file.source, chunk, checkpoint);
            if (!digest) {
                return std::unexpected(digest.error());
            }
            add(StringView(file.name.data(), file.name.size()), *digest);
        }

        ExportBundleIndex index;
        for (const uint8_t byte : stamp.Finish()) {
            index.stamp += Format("{:02x}", byte);
        }
        index.text = Format("{}\n{}", index.stamp, names);
        return index;
    }

    std::expected<ExportAndroidPlan, String> PlanExportAndroid(const ExportAppRequest& request) {
        auto project = ReadExportProject(request.project);
        if (!project) {
            return std::unexpected(project.error());
        }
        ExportAndroidPlan plan;
        plan.project = eastl::move(*project);
        auto settings = ReadExportAndroidSettings(plan.project);
        if (!settings) {
            return std::unexpected(settings.error());
        }
        plan.settings = eastl::move(*settings);

        const Path resources = CanonicalOr(WithoutTrailingSeparator(request.package));
        const Optional<PackagedContentRoots> roots = FindPackagedContentRoots(resources);
        if (!roots || !roots->editor) {
            return std::unexpected(Format("'{}' is no package of the editor", resources.View()));
        }
        auto player = FindExportAndroidPlayer(resources);
        if (!player) {
            return std::unexpected(player.error());
        }
        plan.player = eastl::move(*player);
        const Path manifestFile = plan.player.folder / kApkFolder / kManifestEntry;
        const auto manifest = ReadFileBytes(manifestFile.View());
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        // Here, and not in the run: a permission the player declares itself is refused only by this
        auto rewritten = RewriteExportAndroidManifest(*manifest, plan.settings);
        if (!rewritten) {
            return std::unexpected(rewritten.error());
        }
        plan.manifest = eastl::move(*rewritten);

        auto output = ResolveExportOutput(request.output, plan.project.folder / "dist" / Format("{}-android-release", plan.project.name), plan.project.folder, *roots, resources.Parent().Parent(),
                                          request.keyFolder);
        if (!output) {
            return std::unexpected(output.error());
        }
        plan.output = eastl::move(*output);
        plan.keyFolder = request.keyFolder.Empty() ? GetExportKeyFolder() : request.keyFolder;
        if (!plan.keyFolder.Empty() && IsExportWithin(plan.keyFolder, plan.project.folder)) {
            return std::unexpected(Format("the signing key cannot lie in the project: {} is inside {} ({} names it)", plan.keyFolder.View(), plan.project.folder.View(), kExportKeyDirVariable));
        }
        if (auto has = HasExportSigningKey(plan.keyFolder); !has) {
            return std::unexpected(has.error());
        }
        auto untouchable = FindExportWithoutTouch(plan.project.folder, plan.player.folder / kEngineFolder);
        if (!untouchable) {
            return std::unexpected(untouchable.error());
        }
        plan.withoutTouch = eastl::move(*untouchable);
        if constexpr (!kExportCanSign) {
            return std::unexpected(String("only the editor on macOS signs an APK"));
        }
        return plan;
    }

    int RunExportAndroid(const ExportAndroidPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel) {
        return AndroidExport(plan, log, runTool, cancel).Run();
    }

}  // namespace BECore
