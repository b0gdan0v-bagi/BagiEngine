#include "ExportApp.h"

#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/EngineVersion.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        /// `package_app.MINIMUM_SYSTEM`
        constexpr StringView kMinimumSystem = "26.0";
        constexpr StringView kNoticesFile = "THIRD_PARTY_NOTICES.txt";
        constexpr StringView kIconName = "AppIcon";
        constexpr StringView kIconFile = "AppIcon.icns";
        /// The folder of a project that holds its own icon
        constexpr StringView kProjectMacFolder = "macos";
        constexpr StringView kApplicationConfig = "config/ApplicationConfig.xml";
        constexpr StringView kContentMounts[] = {"config", "assets"};

        constexpr StringView kCodesign = "/usr/bin/codesign";
        constexpr StringView kOpen = "/usr/bin/open";

        /// The program of the editor's package that can export
        constexpr StringView kPlayerProgram = "BagiPlayer";

        /// The application config the app reads, the project's or else the engine's, as the package's player plays it
        std::expected<String, String> PlayApplicationConfig(const Path& project, const PackagedContentRoots& roots) {
            Path source = project / kApplicationConfig;
            if (!IsFileAt(source)) {
                source = roots.engine / kApplicationConfig;
            }
            // An empty platform folder would name a file below the working folder
            if (roots.platform.Empty()) {
                return std::unexpected(Format("the package has no readable platform/{}", kApplicationConfig));
            }
            return RewritePlayConfig(source, roots.platform / kApplicationConfig);
        }

        String EscapedXmlText(StringView text) {
            String escaped;
            for (const char byte : text) {
                if (byte == '&') {
                    escaped += "&amp;";
                } else if (byte == '<') {
                    escaped += "&lt;";
                } else if (byte == '>') {
                    escaped += "&gt;";
                } else {
                    escaped.push_back(byte);
                }
            }
            return escaped;
        }

        /// The keys of `package_app.info_plist` for an app. CFBundleVersion is 1: a friend's Mac has no `git` to count commits with
        String InfoPlist(const ExportProject& project) {
            const String name = EscapedXmlText(StringView(project.name.data(), project.name.size()));
            String plist = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                           "<plist version=\"1.0\">\n<dict>\n";
            const auto add = [&plist](StringView key, StringView escapedValue) { plist += Format("  <key>{}</key>\n  <string>{}</string>\n", key, escapedValue); };
            add("CFBundleDevelopmentRegion", "en");
            add("CFBundleDisplayName", name);
            add("CFBundleExecutable", name);
            add("CFBundleIconFile", kIconName);
            add("CFBundleIdentifier", ExportBundleId(project.name));
            add("CFBundleInfoDictionaryVersion", "6.0");
            add("CFBundleName", name);
            add("CFBundlePackageType", "APPL");
            add("CFBundleShortVersionString", kEngineVersion);
            add("CFBundleVersion", "1");
            add("LSMinimumSystemVersion", kMinimumSystem);
            for (const ExportUsageText& usage : project.usage) {
                add(usage.key, EscapedXmlText(StringView(usage.text.data(), usage.text.size())));
            }
            plist += "  <key>NSHighResolutionCapable</key>\n  <true/>\n</dict>\n</plist>\n";
            return plist;
        }

        std::expected<Vector<String>, String> ListLibraries(const Path& binaries, StringView program) {
            Vector<String> libraries;
            const auto listed = WalkDirectory(binaries.View(), WalkMode::Folder, [&libraries, program](StringView name, FileKind kind) {
                if (kind == FileKind::File && name != program && !name.starts_with(".")) {
                    libraries.emplace_back(name.data(), name.size());
                }
                return true;
            });
            if (!listed) {
                return std::unexpected(listed.error());
            }
            eastl::sort(libraries.begin(), libraries.end());
            return libraries;
        }

        /// The steps of one run of a plan
        class AppExport {
        public:
            AppExport(const ExportAppPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel) : _plan(plan), _run(plan.output, log, runTool, cancel) {}

            int Run() {
                return _run.Finish(Make());
            }

        private:
            /// The content folder @p from as a package takes it, into @p to
            ExportOutcome CopyContent(const Path& from, const Path& to) {
                if (auto made = CreateDirectories(to.View()); !made) {
                    return made;
                }
                return WalkExportContent(from, [this, &from, &to](const Path& relative, FileKind kind) -> ExportOutcome {
                    if (kind == FileKind::Directory) {
                        return CreateDirectories((to / relative).View());
                    }
                    if (kind != FileKind::File) {
                        return std::unexpected(Format("'{}' cannot be read: is it a link that leads nowhere?", (from / relative).View()));
                    }
                    return _run.Copy(from / relative, to / relative);
                });
            }

            ExportOutcome Assemble(const Path& app) {
                const Path contents = app / "Contents";
                const Path binaries = contents / "MacOS";
                const Path resources = contents / "Resources";
                const Path content = resources / PackageLayout::kContentFolder;
                const Path appContent = content / PackageLayout::kAppFolder;
                for (const Path& folder : {binaries, appContent}) {
                    if (auto made = CreateDirectories(folder.View()); !made) {
                        return made;
                    }
                }
                if (auto copied = CopyContent(_plan.engineContent, content / PackageLayout::kEngineFolder); !copied) {
                    return copied;
                }
                for (const StringView mount : kContentMounts) {
                    if (const Path from = _plan.project.folder / mount; IsDirectory(from.View())) {
                        if (auto copied = CopyContent(from, appContent / mount); !copied) {
                            return copied;
                        }
                    }
                }
                if (auto copied = _run.Copy(_plan.project.folder / kProjectManifestFile, appContent / kProjectManifestFile); !copied) {
                    return copied;
                }
                if (auto written = _run.WriteText(content / PackageLayout::kPlatformFolder / kApplicationConfig, _plan.applicationConfig); !written) {
                    return written;
                }
                const String marker = Format("{}\n{}\n", _plan.project.name, PackageLayout::kBundleLine);
                if (auto written = _run.WriteText(resources / PackageLayout::kMarkerFile, marker); !written) {
                    return written;
                }
                if (auto copied = _run.Copy(_plan.notices, resources / kNoticesFile); !copied) {
                    return copied;
                }
                if (auto copied = _run.Copy(_plan.icon, resources / kIconFile); !copied) {
                    return copied;
                }
                // Copied by the engine, byte by byte: a tool that copies files would take the editor's quarantine attribute along
                for (const String& library : _plan.libraries) {
                    if (auto copied = _run.Copy(_plan.binaries / library, binaries / library); !copied) {
                        return copied;
                    }
                }
                if (auto copied = _run.Copy(_plan.binaries / _plan.program, binaries / _plan.project.name); !copied) {
                    return copied;
                }
                return _run.WriteText(contents / "Info.plist", _plan.infoPlist);
            }

            /// The folders the engine makes are closed to other users and its copies are not executable
            ExportOutcome SetModes(const Path& app) {
                const StringView readable[] = {kExportChmod, "-R", "a+rX", _run.GetPartial().View()};
                if (auto done = _run.RequireTool(readable); !done) {
                    return done;
                }
                Vector<Path> binaries;
                for (const String& library : _plan.libraries) {
                    binaries.push_back(app / "Contents" / "MacOS" / library);
                }
                binaries.push_back(app / "Contents" / "MacOS" / _plan.project.name);
                Vector<StringView> argv{kExportChmod, "a+x"};
                for (const Path& binary : binaries) {
                    argv.push_back(binary.View());
                }
                return _run.RequireTool({argv.data(), argv.size()});
            }

            /// Ad hoc: the libraries, then the bundle, whose signature seals its resources. An app that cannot be signed still runs on this Mac
            ExportOutcome Sign(const Path& app) {
                Vector<Path> targets;
                for (const String& library : _plan.libraries) {
                    targets.push_back(app / "Contents" / "MacOS" / library);
                }
                targets.push_back(app);
                for (const Path& target : targets) {
                    if (auto checked = _run.Checkpoint(); !checked) {
                        return checked;
                    }
                    const StringView argv[] = {kCodesign, "--force", "--sign", "-", "--timestamp=none", target.View()};
                    const auto code = _run.Tool(argv);
                    if (!code || *code != 0) {
                        // A cancel ends the tool too, and that is no app that cannot be signed
                        if (auto cancelled = _run.Checkpoint(); !cancelled) {
                            return cancelled;
                        }
                        _run.Say(Format("warning: cannot sign {}: the app is not signed and runs on this Mac only", target.View()));
                        return {};
                    }
                }
                const StringView verify[] = {kCodesign, "--verify", "--deep", "--strict", app.View()};
                return _run.RequireTool(verify);
            }

            ExportOutcome Make() {
                const String bundle = Format("{}.app", _plan.project.name);
                const Path app = _run.GetPartial() / bundle;

                _run.Step(1, "copy");
                if (auto opened = _run.OpenPartial(Format("{}/Contents/MacOS/{}\n", bundle, _plan.project.name)); !opened) {
                    return opened;
                }
                if (auto assembled = Assemble(app); !assembled) {
                    return assembled;
                }
                if (auto modes = SetModes(app); !modes) {
                    return modes;
                }

                _run.Step(2, "sign");
                if (auto signedApp = Sign(app); !signedApp) {
                    return signedApp;
                }

                _run.Step(3, "zip");
                // ditto, not a zip library: it keeps the executable bits and the signature
                const Path archive = _run.GetPartial() / Format("{}-macos-arm64.zip", _plan.project.name);
                const StringView zip[] = {kExportDitto, "-c", "-k", "--keepParent", app.View(), archive.View()};
                if (auto zipped = _run.RequireTool(zip); !zipped) {
                    return zipped;
                }
                return _run.ReplaceOutput();
            }

            const ExportAppPlan& _plan;
            ExportRun _run;
        };

    }  // namespace

    Optional<Path> FindExportPackage(const Path& executableDirectory) {
        const Path resources = WithoutTrailingSeparator(executableDirectory);
        const Optional<PackagedContentRoots> roots = FindPackagedContentRoots(resources);
        if (!roots || !roots->editor || StringView(roots->program) != kPlayerProgram || !IsFileAt(resources.Parent() / "MacOS" / kPlayerProgram)) {
            return {};
        }
        return resources;
    }

    const Optional<Path>& GetExportPackage() {
        static const Optional<Path> package = FindExportPackage(ExecutableDirectory());
        return package;
    }

    std::expected<Vector<String>, String> BuildExportedAppRunLaunch(StringView folder) {
        const Path output(folder);
        // The first line of the folder's marker is the program inside the bundle
        const Optional<PackagedContentRoots> marker = FindPackagedContentRoots(output);
        const StringView program = marker ? StringView(marker->program) : StringView();
        const size_t bundleEnd = program.find('/');
        if (bundleEnd == StringView::npos) {
            return std::unexpected(Format("'{}' holds no exported app", folder));
        }
        const Path app = output / program.substr(0, bundleEnd);
        return Vector<String>{String(kOpen.data(), kOpen.size()), String("-n"), String(app.View())};
    }

    std::expected<ExportAppPlan, String> PlanExportApp(const ExportAppRequest& request) {
        auto project = ReadExportProject(request.project);
        if (!project) {
            return std::unexpected(project.error());
        }
        const Path resources = CanonicalOr(WithoutTrailingSeparator(request.package));
        const Optional<PackagedContentRoots> roots = FindPackagedContentRoots(resources);
        if (!roots || !roots->editor) {
            return std::unexpected(Format("'{}' is no package of the editor", resources.View()));
        }
        const Path contents = resources.Parent();

        ExportAppPlan plan;
        plan.project = eastl::move(*project);
        plan.engineContent = roots->engine;
        plan.binaries = contents / "MacOS";
        plan.program = roots->program;
        plan.notices = resources / kNoticesFile;
        plan.icon = plan.project.folder / kProjectMacFolder / kIconFile;
        if (!IsFileAt(plan.icon)) {
            plan.icon = resources / kIconFile;
        }
        if (plan.program.empty() || !IsFileAt(plan.binaries / plan.program)) {
            return std::unexpected(Format("the package has no program '{}' in '{}'", plan.program, plan.binaries.View()));
        }
        for (const Path* file : {&plan.notices, &plan.icon}) {
            if (!IsFileAt(*file)) {
                return std::unexpected(Format("the package has no '{}'", file->View()));
            }
        }
        if (!IsDirectory((plan.engineContent / "config").View())) {
            return std::unexpected(Format("the package has no '{}'", (plan.engineContent / "config").View()));
        }
        auto libraries = ListLibraries(plan.binaries, StringView(plan.program.data(), plan.program.size()));
        if (!libraries) {
            return std::unexpected(libraries.error());
        }
        plan.libraries = eastl::move(*libraries);
        auto output = ResolveExportOutput(request.output, plan.project.folder / "dist" / Format("{}-app", plan.project.name), plan.project.folder, *roots, contents.Parent());
        if (!output) {
            return std::unexpected(output.error());
        }
        plan.output = eastl::move(*output);
        auto config = PlayApplicationConfig(plan.project.folder, *roots);
        if (!config) {
            return std::unexpected(config.error());
        }
        plan.applicationConfig = eastl::move(*config);
        plan.infoPlist = InfoPlist(plan.project);
        return plan;
    }

    int RunExportApp(const ExportAppPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel) {
        return AppExport(plan, log, runTool, cancel).Run();
    }

}  // namespace BECore
