#include <BECore/ExportTrees.h>
#include <BECore/ExportWebCases.h>
#include <BECore/Utils/Sha256.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Export/ExportWeb.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPlayerIndex = "<html><head><title>BagiEngine</title></head><body></body></html>";
        constexpr StringView kProjectPlaceholder = "{project}";

        String Sha256Hex(StringView data) {
            String text;
            for (const uint8_t byte : Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(data.data()), data.size()))) {
                text += Format("{:02x}", byte);
            }
            return text;
        }

        String ListedEntry(StringView data) {
            return Format("{{\"sha256\": \"{}\", \"size\": {}}}", Sha256Hex(data), data.size());
        }

        /// chmod and ditto: keeps each command, and what the zip was made of
        struct FakeWebTools {
            std::expected<ToolResult, String> operator()(Span<const StringView> argv, const ToolRunLimits&) {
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
                    zipped = ReadExportTree(Path(argv[argv.size() - 2]));
                    WriteFile(Path(argv.back()), "zip");
                }
                return ToolResult{};
            }

            Vector<String> commands;
            ExportTree zipped;
            String failOn;
            String cancelOn;
            std::atomic<bool>* cancelAt = nullptr;
        };

        /// The pack of a page as web/project_pack.js reads it: each file's path and bytes in the order of the index
        struct Pack {
            String name;
            uint64_t format = 0;
            ExportTree files;

            /// Nothing for a path the pack does not hold
            [[nodiscard]] String Of(StringView path) const {
                for (const auto& [held, bytes] : files) {
                    if (StringView(held.data(), held.size()) == path) {
                        return bytes;
                    }
                }
                return {};
            }
        };

        Pack ReadPack(const Path& page) {
            Pack pack;
            const String index = ReadFile(page / "project.json");
            const String data = ReadFile(page / "project.data");
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(index).has_value()) << index.c_str();
            const JsonView root(tape, 0);
            EXPECT_TRUE(root.Find("format") && root.Find("name") && root.Find("files"));
            pack.format = root.Find("format")->AsUint64().value_or(0);
            EXPECT_TRUE(root.Find("name")->ReadText(pack.name));
            size_t at = 0;
            String path;
            for (const JsonView file : root.Find("files")->Items()) {
                EXPECT_TRUE(file.Find("path") && file.Find("path")->ReadText(path));
                const uint64_t size = file.Find("size")->AsUint64().value_or(0);
                EXPECT_LE(at + size, data.size());
                pack.files.emplace_back(path, data.substr(at, size));
                at += size;
            }
            EXPECT_EQ(at, data.size());
            return pack;
        }

        class ExportWebTest : public ::testing::Test {
        protected:
            ExportWebTest() {
                Package("MacOS/BagiPlayer", "the player");
                Package("Resources/bagi-package.txt", "BagiPlayer\neditor\n");
                Package("Resources/content/engine/config/ApplicationConfig.xml", "<root mode=\"Editor\" renderer=\"EngineRenderer\"/>\n");
                Package("Resources/web-player/ApplicationConfig.xml", "<root renderer=\"WebGpu\" fallbackRenderer=\"WebGl\" mode=\"Play\"/>\n");
                Page("index.html", kPlayerIndex);
                // What a page with compressed copies would carry: the old title must not be served from them
                Page("index.html.gz", "old");
                Page("index.html.br", "old");
                Page("BagiPlayer.js", "the script");
                Page("BagiPlayer.wasm", "the module");
                Page("icons/stale.png", "the player's icon");
                Page("manifest.json", Format("{{\"game\": \"BagiPlayer\", \"threads\": false, \"files\": {{\"BagiPlayer.js\": {}, \"BagiPlayer.wasm\": {}, \"icons/stale.png\": {}, "
                                             "\"index.html\": {{\"sha256\": \"old\", \"size\": 1, \"gzip\": 3, \"brotli\": 3}}}}}}",
                                             ListedEntry("the script"), ListedEntry("the module"), ListedEntry("the player's icon")));

                Project("project.xml", "<project name=\"My &lt;Game&gt;\" startScene=\"Menu\"/>\n");
                Project("config/SceneConfig.xml", "<SceneManager><scenes><scene name=\"Menu\"/></scenes></SceneManager>");
                Project("assets/art/hero.png", "hero");
            }

            void Package(StringView name, StringView text) {
                WriteFile(_contents / name, text);
            }

            void Page(StringView name, StringView text) {
                WriteFile(_contents / "Resources" / "web-player" / "page" / name, text);
            }

            void Project(StringView name, StringView text) {
                WriteFile(_project / name, text);
            }

            [[nodiscard]] ExportAppRequest Request(const Path& output = {}) const {
                return {.package = _contents / "Resources", .project = _project, .output = output, .platform = ExportPlatform::Web, .keyFolder = Path(_folder.PathOf("keys"))};
            }

            std::expected<ExportWebPlan, String> Plan(const Path& output = {}) const {
                return PlanExportWeb(Request(output));
            }

            /// The exit code of one export into the default folder; the log is in _log
            int Export() {
                const auto plan = Plan();
                if (!plan) {
                    ADD_FAILURE() << plan.error().c_str();
                    return -1;
                }
                const Path logFile(_folder.PathOf("export.log"));
                auto log = File::Open(logFile, FileMode::Write);
                if (!log) {
                    ADD_FAILURE() << log.error().c_str();
                    return -1;
                }
                const int code = RunExportWeb(*plan, *log, _tools, _cancel);
                EXPECT_TRUE(log->Close().has_value());
                _log = ReadFile(logFile);
                return code;
            }

            bool Logged(StringView part) const {
                return _log.find(part.data(), 0, part.size()) != String::npos;
            }

            /// The project folder with every link resolved, as the plan holds it
            Path Canonical() const {
                const auto canonical = CanonicalPath(_project.View());
                EXPECT_TRUE(canonical.has_value());
                return Path(canonical ? *canonical : String());
            }

            Path Output() const {
                return Canonical() / "dist" / "My Game-web-release";
            }

            TestTempFolder _folder{"export_web"};
            Path _contents{Path(_folder.PathOf("BagiEngine.app")) / "Contents"};
            Path _project{Path(_folder.PathOf("project"))};
            FakeWebTools _tools;
            std::atomic<bool> _cancel{false};
            String _log;
        };

    }  // namespace

    TEST_F(ExportWebTest, ThePageIsThePlayersWithTheProjectsPackNameAndStreamedFiles) {
        for (const StringView keptOut : {StringView("AGENTS.md"), StringView("macos/AppIcon.icns"), StringView("permissions.json"), StringView("web/config/Web.xml"), StringView("dist/old/file"),
                                         StringView("assets/.DS_Store"), StringView("assets/art/hero.artgen.json"), StringView("assets/model.blendsource.json"), StringView("config/imgui.ini"),
                                         StringView("assets/Sea.slang"), StringView("sources/make_rock.py")}) {
            Project(keptOut, "{}");
        }
        Project("config/ApplicationConfig.xml", "<root type=\"Fabric\" renderer=\"Desktop\" mode=\"Editor\"><clearColor r=\"7\"/></root>");
        Project("config/streamed/road.xml", "<node/>");
        Project("assets/streamed/road.bin", "road");
        // Only a top-level folder of that name is published beside the page
        Project("assets/art/streamed/deep.png", "deep");
        const ExportTree before = ReadExportTree(_project);

        ASSERT_EQ(Export(), 0) << _log.c_str();

        const Path out = Output();
        EXPECT_EQ(ExportTreeNames(ReadExportTree(out)),
                  (Vector<String>{"BagiPlayer.js", "BagiPlayer.wasm", "My Game-web.zip", "bagi-package.txt", "icons/apple-touch-icon.png", "icons/icon-192.png", "icons/icon-512.png", "index.html",
                                  "manifest.json", "manifest.webmanifest", "project.data", "project.json", "streamed/project/assets/streamed/road.bin", "streamed/project/config/streamed/road.xml"}));
        const Pack pack = ReadPack(out);
        EXPECT_EQ(pack.format, 1u);
        EXPECT_EQ(pack.name, "My <Game>");
        EXPECT_EQ(ExportTreeNames(pack.files), (Vector<String>{"/bagi/project/project.xml", "/bagi/project/config/ApplicationConfig.xml", "/bagi/project/config/SceneConfig.xml",
                                                               "/bagi/project/assets/art/hero.png", "/bagi/project/assets/art/streamed/deep.png", "/bagi/streamed/index.xml"}));
        EXPECT_EQ(pack.Of("/bagi/project/project.xml"), ReadFile(_project / "project.xml"));
        EXPECT_EQ(pack.Of("/bagi/project/assets/art/hero.png"), "hero");
        EXPECT_NE(pack.Of("/bagi/streamed/index.xml").find("url=\"streamed/project/assets/streamed/road.bin\" size=\"4\""), String::npos);
        const String config = pack.Of("/bagi/project/config/ApplicationConfig.xml");
        for (const StringView part :
             {StringView("renderer=\"WebGpu\""), StringView("fallbackRenderer=\"WebGl\""), StringView("mode=\"Play\""), StringView("type=\"Fabric\""), StringView("<clearColor r=\"7\"")}) {
            EXPECT_NE(config.find(part.data(), 0, part.size()), String::npos) << part.data() << " in " << config.c_str();
        }
        EXPECT_EQ(ReadFile(out / "streamed" / "project" / "assets" / "streamed" / "road.bin"), "road");
        EXPECT_EQ(ReadFile(out / "index.html"), "<html><head><title>My &lt;Game&gt;</title></head><body></body></html>");
        EXPECT_EQ(ReadFile(out / "bagi-package.txt"), "index.html\n");
        ExportTree after = ReadExportTree(_project);
        after.erase(eastl::remove_if(after.begin(), after.end(), [](const auto& file) { return StringView(file.first.data(), file.first.size()).starts_with("dist/My Game-web-release/"); }),
                    after.end());
        EXPECT_EQ(after, before);
        EXPECT_TRUE(Logged(Format("== export ok: {}\n", out.View()))) << _log.c_str();
    }

    TEST_F(ExportWebTest, TheManifestListsThePageAsItIsOnDisk) {
        // Longer than what is read at once
        const String large(size_t{3} * 1024 * 1024 + 5, 'x');
        Project("assets/art/large.bin", StringView(large.data(), large.size()));
        Project("assets/streamed/road.bin", "road");

        ASSERT_EQ(Export(), 0) << _log.c_str();

        const Path out = Output();
        EXPECT_EQ(ReadPack(out).Of("/bagi/project/assets/art/large.bin").size(), large.size());
        const String manifest = ReadFile(out / "manifest.json");
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(manifest).has_value()) << manifest.c_str();
        const JsonView root(tape, 0);
        ASSERT_TRUE(root.Find("game") && root.Find("threads") && root.Find("files"));
        EXPECT_EQ(root.Find("threads")->AsBool(), false);
        Vector<String> listed;
        String name;
        String sha256;
        for (const JsonMember member : root.Find("files")->Members()) {
            ASSERT_TRUE(member.key.ReadText(name));
            SCOPED_TRACE(name.c_str());
            listed.push_back(name);
            const String bytes = ReadFile(out / name);
            ASSERT_TRUE(member.value.Find("size") && member.value.Find("sha256") && member.value.Find("sha256")->ReadText(sha256));
            EXPECT_EQ(member.value.Find("size")->AsUint64(), bytes.size());
            EXPECT_EQ(sha256, Sha256Hex(StringView(bytes.data(), bytes.size())));
            EXPECT_FALSE(member.value.Find("gzip").has_value());
        }
        eastl::sort(listed.begin(), listed.end());
        Vector<String> onDisk = ExportTreeNames(ReadExportTree(out));
        onDisk.erase(eastl::remove_if(onDisk.begin(), onDisk.end(), [](const String& file) { return file == "manifest.json" || file == "bagi-package.txt" || file == "My Game-web.zip"; }),
                     onDisk.end());
        EXPECT_EQ(listed, onDisk);
    }

    TEST_F(ExportWebTest, TheZipIsMadeOfThePageAloneWithItsFilesAtTheRoot) {
        ASSERT_EQ(Export(), 0) << _log.c_str();

        const Path partial(Format("{}.partial", Output().View()));
        EXPECT_EQ(_tools.commands, (Vector<String>{
                                       Format("/bin/chmod -R a+rX {}", partial.View()),
                                       Format("/usr/bin/ditto -c -k --norsrc --noextattr {} {}", (partial / ".page").View(), (partial / "My Game-web.zip").View()),
                                   }));
        ExportTree page = ReadExportTree(Output());
        page.erase(eastl::remove_if(page.begin(), page.end(), [](const auto& file) { return file.first == "bagi-package.txt" || file.first == "My Game-web.zip"; }), page.end());
        EXPECT_EQ(_tools.zipped, page);
    }

    TEST_F(ExportWebTest, TheSharedCasesOfAStreamedProjectGiveTheirIndexAndFiles) {
        const ExportWebCases cases;
        const JsonView list = cases.Section("streamed");
        ASSERT_GT(list.Size(), 0u);
        size_t at = 0;
        for (const JsonView entry : list.Items()) {
            const String name = CaseText(entry, "name");
            SCOPED_TRACE(name.c_str());
            const String folderName = Format("case-{}", at++);
            _project = Path(_folder.PathOf(folderName.c_str()));
            ASSERT_NO_FATAL_FAILURE(WriteCaseProject(_project, entry));
            Project("project.xml", "<project name=\"My Game\" startScene=\"Menu\"/>\n");

            if (entry.Find("refused")) {
                String refused = CaseText(entry, "refused");
                const Path folder = Canonical();
                for (size_t found = refused.find(kProjectPlaceholder.data()); found != String::npos; found = refused.find(kProjectPlaceholder.data())) {
                    refused.replace(found, kProjectPlaceholder.size(), folder.View().data(), folder.View().size());
                }
                const auto plan = Plan();
                ASSERT_FALSE(plan.has_value());
                EXPECT_EQ(plan.error(), refused);
                continue;
            }
            ASSERT_EQ(Export(), 0) << _log.c_str();
            const Path out = Output();
            EXPECT_EQ(ReadPack(out).Of("/bagi/streamed/index.xml"), CaseText(entry, "index"));
            ASSERT_TRUE(entry.Find("published"));
            String path;
            for (const JsonView item : entry.Find("published")->Items()) {
                ASSERT_TRUE(item.ReadText(path));
                EXPECT_TRUE(IsFile(out / path)) << path.c_str();
            }
        }
    }

    TEST_F(ExportWebTest, AProjectOrAPackageThatCanGiveNoPageIsRefusedWithNothingWritten) {
        const auto expectRefused = [this](StringView part) {
            const ExportTree before = ReadExportTree(_folder.PathOf(""));
            const auto plan = Plan();
            ASSERT_FALSE(plan.has_value()) << "expected a refusal about " << part.data();
            EXPECT_NE(plan.error().find(part.data(), 0, part.size()), String::npos) << plan.error().c_str();
            EXPECT_EQ(ReadExportTree(_folder.PathOf("")), before);
        };

        Project("config/fx/glow.shader", "<shader/>");
        expectRefused("a build of the engine can");
        RemoveFileIfPresent(_project / "config" / "fx" / "glow.shader");

        Project("web/app.json", "{\"orientation\": \"upright\"}");
        expectRefused("orientation");
        RemoveFileIfPresent(_project / "web" / "app.json");

        const Path player = _contents / "Resources" / "web-player";
        for (const StringView missing : {StringView("page/manifest.json"), StringView("page/index.html"), StringView("ApplicationConfig.xml")}) {
            SCOPED_TRACE(missing.data());
            const String text = ReadFile(player / missing);
            RemoveFileIfPresent(player / missing);
            EXPECT_FALSE(FindExportWebPlayer(_contents / "Resources").has_value());
            expectRefused("no web player");
            WriteFile(player / missing, text);
        }
        EXPECT_EQ(FindExportWebPlayer(_contents / "Resources"), player);

        const String manifest = ReadFile(player / "page" / "manifest.json");
        Page("manifest.json", "{\"game\": \"BagiPlayer\"}");
        expectRefused("lists no files");
        Page("manifest.json", manifest);
        Page("index.html", "<html></html>");
        expectRefused("<title>");
        Page("index.html", kPlayerIndex);

        Project("assets/streamed/road.bin", "road");
        Page("streamed/own.bin", "the player's");
        expectRefused("streamed files of its own");
        RemoveDirectory(player / "page" / "streamed");

        Project("dist/My Game-web-release/letter.txt", "mine");
        expectRefused("is not empty and is no package");
    }

    TEST_F(ExportWebTest, AnExportReplacesThePageBeforeItAndAFailedOrCancelledOneLeavesIt) {
        ASSERT_EQ(Export(), 0) << _log.c_str();
        Project("assets/art/hero.png", "a new hero");
        ASSERT_EQ(Export(), 0) << _log.c_str();
        const Path out = Output();
        EXPECT_EQ(ReadPack(out).Of("/bagi/project/assets/art/hero.png"), "a new hero");
        const ExportTree page = ReadExportTree(out);

        Project("assets/art/hero.png", "one more");
        const Path partial(Format("{}.partial", out.View()));
        _tools.failOn = "ditto";
        EXPECT_EQ(Export(), 1);
        EXPECT_TRUE(Logged("== export failed: ")) << _log.c_str();
        EXPECT_EQ(ReadExportTree(out), page);
        EXPECT_FALSE(PathExists(partial));

        _tools.failOn.clear();
        _tools.cancelOn = "chmod";
        _tools.cancelAt = &_cancel;
        EXPECT_EQ(Export(), kExportExitCancelled);
        EXPECT_TRUE(Logged("== export cancelled\n")) << _log.c_str();
        EXPECT_EQ(ReadExportTree(out), page);
        EXPECT_FALSE(PathExists(partial));
    }

    TEST_F(ExportWebTest, TheLauncherRunsAWebRequestAsThePagesExportOnItsThread) {
        const auto launcher = MakeExportLauncher(kExportKillGraceMs, [this](Span<const StringView> argv, const ToolRunLimits& limits) { return _tools(argv, limits); });
        auto process = launcher->StartPackageExport(Request(), _folder.PathOf("export.log"));
        ASSERT_TRUE(process.has_value()) << process.error().c_str();

        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = (*process)->Poll()).has_value(); }));

        EXPECT_EQ(code, 0);
        EXPECT_TRUE(IsFile(Output() / "index.html"));
        _log = ReadFile(Path(_folder.PathOf("export.log")));
        EXPECT_TRUE(Logged(Format("== export ok: {}\n", Output().View()))) << _log.c_str();
    }

}  // namespace BECore::Tests
