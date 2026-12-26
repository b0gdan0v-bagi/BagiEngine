#include <BECore/Utils/EngineVersion.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <EASTL/sort.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportLaunch.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Tree = Vector<Pair<String, String>>;

        /// Every file below @p folder with its bytes, sorted by path
        Tree ReadTree(const Path& folder) {
            Tree tree;
            const auto walked = WalkDirectory(folder.View(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
                if (kind == FileKind::File) {
                    tree.emplace_back(String(relative.data(), relative.size()), ReadFile(folder / relative));
                }
                return true;
            });
            EXPECT_TRUE(walked.has_value()) << folder.CStr();
            eastl::sort(tree.begin(), tree.end());
            return tree;
        }

        Vector<String> Names(const Tree& tree) {
            Vector<String> names;
            for (const auto& [name, text] : tree) {
                names.push_back(name);
            }
            return names;
        }

        /// chmod, codesign and ditto: keeps each command and makes the zip
        struct FakeTools {
            std::expected<ToolResult, String> operator()(Span<const StringView> argv, const ToolRunLimits& limits) {
                givenLimits.push_back(limits);
                String command;
                for (const StringView argument : argv) {
                    command += command.empty() ? "" : " ";
                    command.append(argument.data(), argument.size());
                }
                commands.push_back(command);
                if (cancelAt != nullptr && command.find(cancelOn) != String::npos) {
                    cancelAt->store(true);
                }
                if (!failOn.empty() && command.find(failOn) != String::npos) {
                    return ToolResult{1, "", "the tool said no"};
                }
                if (argv.front() == "/usr/bin/ditto") {
                    WriteFile(Path(argv.back()), "zip");
                }
                return ToolResult{};
            }

            Vector<String> commands;
            Vector<ToolRunLimits> givenLimits;
            String failOn;
            String cancelOn;
            std::atomic<bool>* cancelAt = nullptr;
        };

        class ExportAppTest : public ::testing::Test {
        protected:
            ExportAppTest() {
                Package("MacOS/BagiPlayer", "the player");
                Package("MacOS/libSDL3.0.dylib", "sdl");
                Package("Resources/bagi-package.txt", "BagiPlayer\neditor\n");
                Package("Resources/THIRD_PARTY_NOTICES.txt", "notices");
                Package("Resources/AppIcon.icns", "the engine's icon");
                Package("Resources/content/engine/config/ApplicationConfig.xml", "<?xml version=\"1.0\"?>\n<root mode=\"Editor\" renderer=\"EngineRenderer\"/>\n");
                Package("Resources/content/engine/config/shaders/quad.slang", "source");
                Package("Resources/content/engine/config/shaders/quad.shaderbin", "cooked");
                Package("Resources/content/engine/assets/fonts/a.ttf", "font");
                Package("Resources/content/app/config/SceneConfig.xml", "<SceneManager/>");
                Package("Resources/content/platform/config/ApplicationConfig.xml", "<root renderer=\"Metal\" fallbackRenderer=\"Sdl\" mode=\"Editor\"><clearColor r=\"1\"/></root>");
                Package("Resources/content/platform/config/ReleaseConfig.xml", "<root url=\"https://example.invalid\"/>");

                Project("project.xml", "<project name=\"My Game\" startScene=\"Menu\"/>\n");
                Project("config/SceneConfig.xml", "<SceneManager><scenes><scene name=\"Menu\"/></scenes></SceneManager>");
                Project("config/ApplicationConfig.xml", "<?xml version=\"1.0\"?>\n<root mode=\"Editor\" renderer=\"Mine\" type=\"Fabric\">\n  <clearColor r=\"7\"/>\n</root>\n");
                Project("assets/art/hero.png", "hero");
                Project("permissions.json", "{\"apple\": {\"usage\": {\"NSMicrophoneUsageDescription\": \"To sing & <hum>.\"}}}");
            }

            void Package(StringView name, StringView text) {
                WriteFile(_contents / name, text);
            }

            void Project(StringView name, StringView text) {
                WriteFile(_project / name, text);
            }

            std::expected<ExportAppPlan, String> Plan(const Path& output = {}) const {
                return PlanExportApp({_contents / "Resources", _project, output});
            }

            /// A launcher whose export runs the fake tools, the first of them only after @p beforeFirstTool returned
            UniquePtr<IExportLauncher> Launcher(MoveOnlyFunction<void()> beforeFirstTool) {
                return MakeExportLauncher(kExportKillGraceMs, [this, wait = std::move(beforeFirstTool)](Span<const StringView> argv, const ToolRunLimits& limits) {
                    if (!_entered.exchange(true)) {
                        wait();
                    }
                    return _tools(argv, limits);
                });
            }

            std::expected<UniquePtr<IExportProcess>, String> Start(IExportLauncher& launcher) const {
                return launcher.StartPackageExport({.package = _contents / "Resources", .project = _project, .output = {}}, _folder.PathOf("export.log"));
            }

            /// The exit code of one export into the default folder; the log is in _log
            int Export() {
                const auto plan = Plan();
                if (!plan) {
                    ADD_FAILURE() << plan.error().c_str();
                    return -1;
                }
                const Path logFile = Path(_folder.PathOf("export.log"));
                auto log = File::Open(logFile, FileMode::Write);
                if (!log) {
                    ADD_FAILURE() << log.error().c_str();
                    return -1;
                }
                const int code = RunExportApp(*plan, *log, _tools, _cancel);
                EXPECT_TRUE(log->Close().has_value());
                _log = ReadFile(logFile);
                return code;
            }

            bool Logged(StringView part) const {
                return _log.find(part.data(), 0, part.size()) != String::npos;
            }

            /// The output folder with every link resolved, as the plan holds it
            Path Output() const {
                const auto canonical = CanonicalPath(_project.View());
                EXPECT_TRUE(canonical.has_value());
                return Path(canonical ? *canonical : String()) / "dist" / "My Game-app";
            }

            TestTempFolder _folder{"export_app"};
            Path _contents{Path(_folder.PathOf("BagiEngine.app")) / "Contents"};
            Path _project{Path(_folder.PathOf("project"))};
            FakeTools _tools;
            std::atomic<bool> _cancel{false};
            std::atomic<bool> _entered{false};
            String _log;
        };

    }  // namespace

    TEST_F(ExportAppTest, TheAppHoldsThePackagesPlayerUnderTheProjectsNameAndItsContent) {
        for (const StringView keptOut :
             {StringView("AGENTS.md"), StringView("assets/.DS_Store"), StringView("config/imgui.ini"), StringView("assets/art/hero.artgen.json"), StringView("dist/old/file")}) {
            Project(keptOut, "not shipped");
        }
        const Path shared = Path(_folder.PathOf("shared"));
        WriteFile(shared / "sound.wav", "boom");
// A link needs a right that a Windows account may not have; the folder stands in for one there
#ifndef _WIN32
        CreateSymlink(_project / "assets" / "linked", shared);
#else
        WriteFile(_project / "assets" / "linked" / "sound.wav", "boom");
#endif
        const Tree projectBefore = ReadTree(_project / "config");
        const Tree assetsBefore = ReadTree(_project / "assets" / "art");

        ASSERT_EQ(Export(), 0) << _log.c_str();

        const Path out = Output();
        const Path app = out / "My Game.app" / "Contents";
        EXPECT_EQ(Names(ReadTree(out)), (Vector<String>{
                                            "My Game-macos-arm64.zip",
                                            "My Game.app/Contents/Info.plist",
                                            "My Game.app/Contents/MacOS/My Game",
                                            "My Game.app/Contents/MacOS/libSDL3.0.dylib",
                                            "My Game.app/Contents/Resources/AppIcon.icns",
                                            "My Game.app/Contents/Resources/THIRD_PARTY_NOTICES.txt",
                                            "My Game.app/Contents/Resources/bagi-package.txt",
                                            "My Game.app/Contents/Resources/content/app/assets/art/hero.png",
                                            "My Game.app/Contents/Resources/content/app/assets/linked/sound.wav",
                                            "My Game.app/Contents/Resources/content/app/config/ApplicationConfig.xml",
                                            "My Game.app/Contents/Resources/content/app/config/SceneConfig.xml",
                                            "My Game.app/Contents/Resources/content/app/project.xml",
                                            "My Game.app/Contents/Resources/content/engine/assets/fonts/a.ttf",
                                            "My Game.app/Contents/Resources/content/engine/config/ApplicationConfig.xml",
                                            "My Game.app/Contents/Resources/content/engine/config/shaders/quad.shaderbin",
                                            "My Game.app/Contents/Resources/content/engine/config/shaders/quad.slang",
                                            "My Game.app/Contents/Resources/content/platform/config/ApplicationConfig.xml",
                                            "bagi-package.txt",
                                        }));
        EXPECT_EQ(ReadFile(app / "MacOS" / "My Game"), "the player");
        EXPECT_EQ(ReadFile(out / "bagi-package.txt"), "My Game.app/Contents/MacOS/My Game\n");
        EXPECT_EQ(ReadFile(app / "Resources" / "bagi-package.txt"), "My Game\napp\n");
        EXPECT_EQ(ReadFile(app / "Resources" / "AppIcon.icns"), "the engine's icon");

        const String config = ReadFile(app / "Resources" / "content" / "platform" / "config" / "ApplicationConfig.xml");
        for (const StringView part :
             {StringView("renderer=\"Metal\""), StringView("fallbackRenderer=\"Sdl\""), StringView("mode=\"Play\""), StringView("type=\"Fabric\""), StringView("<clearColor r=\"7\"")}) {
            EXPECT_NE(config.find(part.data(), 0, part.size()), String::npos) << part.data() << " in " << config.c_str();
        }
        const String plist = ReadFile(app / "Info.plist");
        for (const String& part : {String("<key>CFBundleExecutable</key>\n  <string>My Game</string>"), String("<key>CFBundleIdentifier</key>\n  <string>dev.bagiengine.mygame</string>"),
                                   Format("<key>CFBundleShortVersionString</key>\n  <string>{}</string>", kEngineVersion),
                                   String("<key>NSMicrophoneUsageDescription</key>\n  <string>To sing &amp; &lt;hum&gt;.</string>")}) {
            EXPECT_NE(plist.find(part), String::npos) << part.c_str() << " in " << plist.c_str();
        }
        EXPECT_EQ(plist.find("NSDocumentsFolderUsageDescription"), String::npos);
        EXPECT_EQ(ReadTree(_project / "config"), projectBefore);
        EXPECT_EQ(ReadTree(_project / "assets" / "art"), assetsBefore);
        EXPECT_TRUE(Logged(Format("== export ok: {}\n", out.View()))) << _log.c_str();
    }

    TEST_F(ExportAppTest, AProjectWithoutAnApplicationConfigTakesTheEnginesAndItsOwnIcon) {
        RemoveFileIfPresent(_project / "config" / "ApplicationConfig.xml");
        Project("macos/AppIcon.icns", "the project's icon");

        const auto plan = Plan();

        ASSERT_TRUE(plan.has_value()) << plan.error().c_str();
        EXPECT_NE(plan->applicationConfig.find("renderer=\"Metal\""), String::npos) << plan->applicationConfig.c_str();
        EXPECT_NE(plan->applicationConfig.find("mode=\"Play\""), String::npos);
        EXPECT_EQ(plan->applicationConfig.find("clearColor"), String::npos) << "the platform file gives the renderers alone";
        EXPECT_EQ(ReadFile(plan->icon), "the project's icon");
    }

    TEST_F(ExportAppTest, TheToolsAreModesThenSigningFromTheInsideOutThenTheZip) {
        ASSERT_EQ(Export(), 0) << _log.c_str();

        const Path partial = Path(Format("{}.partial", Output().View()));
        const Path app = partial / "My Game.app";
        const Path library = app / "Contents" / "MacOS" / "libSDL3.0.dylib";
        EXPECT_EQ(_tools.commands, (Vector<String>{
                                       Format("/bin/chmod -R a+rX {}", partial.View()),
                                       Format("/bin/chmod a+x {} {}", library.View(), (app / "Contents" / "MacOS" / "My Game").View()),
                                       Format("/usr/bin/codesign --force --sign - --timestamp=none {}", library.View()),
                                       Format("/usr/bin/codesign --force --sign - --timestamp=none {}", app.View()),
                                       Format("/usr/bin/codesign --verify --deep --strict {}", app.View()),
                                       Format("/usr/bin/ditto -c -k --keepParent {} {}", app.View(), (partial / "My Game-macos-arm64.zip").View()),
                                   }));
    }

    TEST_F(ExportAppTest, EveryToolMayRunAsLongAsALargeProjectNeedsAndIsEndedByTheCancel) {
        ASSERT_EQ(Export(), 0) << _log.c_str();

        ASSERT_FALSE(_tools.givenLimits.empty());
        for (const ToolRunLimits& limits : _tools.givenLimits) {
            EXPECT_GT(limits.timeoutMs, kDefaultToolTimeoutMs);
            EXPECT_EQ(limits.cancel, &_cancel);
        }
    }

    TEST_F(ExportAppTest, ASigningEndedByTheCancelIsACancelAndNoUnsignedApp) {
        _tools.failOn = "--sign";
        _tools.cancelOn = "--sign";
        _tools.cancelAt = &_cancel;

        EXPECT_EQ(Export(), kExportExitCancelled);

        EXPECT_TRUE(Logged("== export cancelled\n")) << _log.c_str();
        EXPECT_FALSE(Logged("warning: cannot sign ")) << _log.c_str();
        EXPECT_FALSE(PathExists(Output()));
    }

    TEST_F(ExportAppTest, AnExportReplacesTheOneBeforeItAndAFailedOrCancelledOneLeavesIt) {
        ASSERT_EQ(Export(), 0) << _log.c_str();
        Project("assets/art/hero.png", "a new hero");
        ASSERT_EQ(Export(), 0) << _log.c_str();
        const Tree package = ReadTree(Output());
        const Path hero = Output() / "My Game.app" / "Contents" / "Resources" / "content" / "app" / "assets" / "art" / "hero.png";
        EXPECT_EQ(ReadFile(hero), "a new hero");

        Project("assets/art/hero.png", "one more");
        for (const StringView failing : {StringView("chmod"), StringView("--verify"), StringView("ditto")}) {
            SCOPED_TRACE(failing.data());
            _tools.failOn = String(failing.data(), failing.size());
            EXPECT_EQ(Export(), 1);
            EXPECT_TRUE(Logged("the tool said no")) << _log.c_str();
            EXPECT_TRUE(Logged("== export failed: ")) << _log.c_str();
            EXPECT_EQ(ReadTree(Output()), package);
            EXPECT_FALSE(PathExists(Path(Format("{}.partial", Output().View()))));
        }

        _tools.failOn.clear();
        _tools.cancelOn = "chmod";
        _tools.cancelAt = &_cancel;
        EXPECT_EQ(Export(), kExportExitCancelled);
        EXPECT_TRUE(Logged("== export cancelled\n")) << _log.c_str();
        EXPECT_EQ(ReadTree(Output()), package);
        EXPECT_FALSE(PathExists(Path(Format("{}.partial", Output().View()))));
    }

    TEST_F(ExportAppTest, AnAppThatCannotBeSignedIsStillMadeWithAWarning) {
        _tools.failOn = "--sign";

        ASSERT_EQ(Export(), 0) << _log.c_str();

        EXPECT_TRUE(Logged("warning: cannot sign ")) << _log.c_str();
        EXPECT_TRUE(IsFile(Output() / "My Game-macos-arm64.zip"));
        for (const String& command : _tools.commands) {
            EXPECT_EQ(command.find("--verify"), String::npos) << command.c_str();
        }
    }

    TEST_F(ExportAppTest, AnOutputThatCouldLoseOrShipAPersonsFilesIsRefusedAndLeftAsItWas) {
        const Path work = Path(_folder.PathOf("work"));
        WriteFile(work / "full" / "letter.txt", "mine");
        WriteFile(work / "file", "mine");
        WriteFile(work / "beside.partial" / "letter.txt", "mine");
        WriteFile(work / "older.previous" / "letter.txt", "mine");
        MakeDirectory(work / "empty");
#ifndef _WIN32
        CreateSymlink(work / "link", work / "empty");
#else
        WriteFile(work / "link" / "letter.txt", "mine");
#endif
        const Path bundle = _contents.Parent();
        const Tree before = ReadTree(_folder.PathOf(""));

        for (const Path& output : {work / "full", work / "file", work / "beside", work / "older", work / "link", _project, work.Parent(), _project / "assets" / "app", _project / "config",
                                   bundle / "Contents" / "out", bundle, _contents / "Resources" / "content" / "engine" / "assets" / "out"}) {
            const auto plan = Plan(output);
            EXPECT_FALSE(plan.has_value()) << output.CStr();
        }

        EXPECT_EQ(ReadTree(_folder.PathOf("")), before);
        EXPECT_TRUE(Plan(work / "empty").has_value());
        EXPECT_TRUE(Plan(work / "new").has_value());
    }

    TEST_F(ExportAppTest, FilesPutIntoTheOutputWhileTheExportRanAreNotDeleted) {
        const auto plan = Plan();
        ASSERT_TRUE(plan.has_value()) << plan.error().c_str();
        WriteFile(plan->output / "letter.txt", "mine");
        auto log = File::Open(Path(_folder.PathOf("export.log")), FileMode::Write);
        ASSERT_TRUE(log.has_value());

        EXPECT_EQ(RunExportApp(*plan, *log, _tools, _cancel), 1);

        EXPECT_EQ(ReadFile(plan->output / "letter.txt"), "mine");
    }

    TEST_F(ExportAppTest, APackageThatLacksWhatAnAppTakesIsRefused) {
        for (const StringView missing : {StringView("MacOS/BagiPlayer"), StringView("Resources/THIRD_PARTY_NOTICES.txt"), StringView("Resources/AppIcon.icns"),
                                         StringView("Resources/content/platform/config/ApplicationConfig.xml"), StringView("Resources/bagi-package.txt")}) {
            SCOPED_TRACE(missing.data());
            const String text = ReadFile(_contents / missing);
            RemoveFileIfPresent(_contents / missing);
            EXPECT_FALSE(Plan().has_value());
            Package(missing, text);
        }
        EXPECT_TRUE(Plan().has_value());
    }

    TEST_F(ExportAppTest, TheExportOnAThreadTellsItsEndAfterTheWholeLog) {
        const auto launcher = Launcher([] {});
        auto process = Start(*launcher);
        ASSERT_TRUE(process.has_value()) << process.error().c_str();

        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = (*process)->Poll()).has_value(); }));

        EXPECT_EQ(code, 0);
        _log = ReadFile(Path(_folder.PathOf("export.log")));
        EXPECT_TRUE(Logged(Format("== export ok: {}\n", Output().View()))) << _log.c_str();
    }

    TEST_F(ExportAppTest, ARefusalOfTheExportOnAThreadIsAFailedStart) {
        const auto launcher = Launcher([] {});
        Project("config/custom.slang", "a shader of the project's own");

        const auto process = Start(*launcher);

        ASSERT_FALSE(process.has_value());
        EXPECT_NE(process.error().find("custom.slang"), String::npos) << process.error().c_str();
    }

    TEST_F(ExportAppTest, ACancelEndsTheExportOnItsThreadWithNothingMade) {
        std::atomic<bool> released{false};
        const auto launcher = Launcher([&released] { WaitUntil([&released] { return released.load(); }); });
        auto process = Start(*launcher);
        ASSERT_TRUE(process.has_value()) << process.error().c_str();
        ASSERT_TRUE(WaitUntil([this] { return _entered.load(); }));
        EXPECT_FALSE((*process)->Poll().has_value());

        (*process)->Cancel();
        released.store(true);
        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = (*process)->Poll()).has_value(); }));

        EXPECT_EQ(code, kExportExitCancelled);
        EXPECT_FALSE(GetFileInfo(Output()).has_value());
        EXPECT_FALSE(GetFileInfo(Path(Format("{}.partial", Output().View()))).has_value());
    }

    TEST_F(ExportAppTest, DestroyingARunningExportCancelsItAndWaitsForItsThread) {
        std::atomic<bool> returned{false};
        // Long enough for the destructor below to have cancelled before the tool returns
        const auto launcher = Launcher([&returned] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            returned.store(true);
        });
        auto process = Start(*launcher);
        ASSERT_TRUE(process.has_value()) << process.error().c_str();
        ASSERT_TRUE(WaitUntil([this] { return _entered.load(); }));

        process->reset();

        EXPECT_TRUE(returned.load());
        EXPECT_FALSE(GetFileInfo(Output()).has_value());
        EXPECT_FALSE(GetFileInfo(Path(Format("{}.partial", Output().View()))).has_value());
        EXPECT_NE(ReadFile(Path(_folder.PathOf("export.log"))).find("== export cancelled"), String::npos);
    }

    TEST_F(ExportAppTest, OnlyAMacBundleOfTheEditorWhoseProgramIsThePlayerExportsByItself) {
        // The system says the folder with a separator at its end
        const Path resources = Path(String(Format("{}/", (_contents / "Resources").View())));
        EXPECT_EQ(FindExportPackage(resources), _contents / "Resources");

        Package("MacOS/BagiDemo", "another program");
        Package("Resources/bagi-package.txt", "BagiDemo\neditor\n");
        EXPECT_FALSE(FindExportPackage(resources).has_value());
        Package("Resources/bagi-package.txt", "BagiPlayer\napp\n");
        EXPECT_FALSE(FindExportPackage(resources).has_value());
        // A package of one folder, as on Windows, has no MacOS beside it
        const Path flat(_folder.PathOf("flat"));
        WriteFile(flat / "BagiPlayer", "the player");
        WriteFile(flat / "bagi-package.txt", "BagiPlayer\neditor\n");
        EXPECT_FALSE(FindExportPackage(flat).has_value());
        EXPECT_FALSE(FindExportPackage(Path()).has_value());
    }

}  // namespace BECore::Tests
