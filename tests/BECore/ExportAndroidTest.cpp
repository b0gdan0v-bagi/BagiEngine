#include <BECore/ExportApkReader.h>
#include <BECore/ExportSignatureCheck.h>
#include <BECore/ExportTrees.h>
#include <BECore/ExportWebCases.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/Export/ExportAndroid.h>
#include <Widgets/Export/ExportAndroidManifest.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Export/ExportSigningKey.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kEngineInput = "<root><actions><item action=\"Jump\" key=\"Space\"/></actions><axes><item axis=\"MoveX\" negativeKey=\"A\" positiveKey=\"D\"/></axes></root>";

        Path ScriptTestFile(StringView name) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "export" / "tests" / name;
        }

        String TextOf(const Vector<uint8_t>& bytes) {
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        class ExportAndroidTest : public ::testing::Test {
        protected:
            ExportAndroidTest() {
                Package("MacOS/BagiPlayer", "the editor");
                Package("Resources/bagi-package.txt", "BagiPlayer\neditor\n");
                Package("Resources/content/engine/config/ApplicationConfig.xml", "<root mode=\"Editor\"/>\n");
                Player("player.json", Format("{{\"format\": 1, \"version\": \"{}\", \"commit\": \"abc\", \"target\": \"BagiPlayer\", \"abi\": \"arm64-v8a\", \"minSdk\": 26}}", kEngineVersion));
                const Vector<uint8_t> manifest = ReadFileBytes(ScriptTestFile("android_manifest.bin"));
                Player("apk/AndroidManifest.xml", {reinterpret_cast<const char*>(manifest.data()), manifest.size()});
                Player("apk/resources.arsc", "table");
                Player("apk/classes.dex", "dex");
                Player("apk/lib/arm64-v8a/libBagiPlayer.so", "library");
                Player("apk/assets/THIRD_PARTY_NOTICES.txt", "notices");
                Player("apk/res/mipmap-mdpi-v4/ic_launcher.png", "SDL's");
                Player("apk/res/mipmap-xxhdpi-v4/ic_launcher.png", "SDL's");
                Player("engine/config/InputActions.xml", kEngineInput);
                Player("engine/mobile/config/ApplicationConfig.xml", "of the phone");
                Player("shaders/Lit.shaderbin", "cooked");

                Project("project.xml", "<project name=\"My Game\" startScene=\"Menu\"/>\n");
                Project("config/SceneConfig.xml", "<SceneManager><scenes><scene name=\"Menu\"/></scenes></SceneManager>");
                Project("assets/art/hero.png", "hero");
            }

            void Package(StringView name, StringView text) {
                WriteFile(_contents / name, text);
            }

            void Player(StringView name, StringView text) {
                WriteFile(_player / name, text);
            }

            void Project(StringView name, StringView text) {
                WriteFile(_project / name, text);
            }

            [[nodiscard]] ExportAppRequest Request() const {
                return {.package = _contents / "Resources", .project = _project, .platform = ExportPlatform::Android, .keyFolder = _keys};
            }

            /// The exit code of the run of @p plan; the log is in _log
            int Run(const ExportAndroidPlan& plan) {
                const Path logFile(_folder.PathOf("export.log"));
                auto log = File::Open(logFile, FileMode::Write);
                if (!log) {
                    ADD_FAILURE() << log.error().c_str();
                    return -1;
                }
                const auto noTool = [](Span<const StringView>, const ToolRunLimits&) -> std::expected<ToolResult, String> { return std::unexpected(String("an APK needs no tool")); };
                const int code = RunExportAndroid(plan, *log, noTool, _cancel);
                EXPECT_TRUE(log->Close().has_value());
                _log = ReadFile(logFile);
                return code;
            }

            int Export() {
                const auto plan = PlanExportAndroid(Request());
                if (!plan) {
                    ADD_FAILURE() << plan.error().c_str();
                    return -1;
                }
                return Run(*plan);
            }

            bool Logged(StringView part) const {
                return _log.find(part.data(), 0, part.size()) != String::npos;
            }

            /// Refused with a sentence that holds @p part, and no file is made or changed
            void ExpectRefused(StringView part) const {
                const ExportTree before = ReadExportTree(_folder.PathOf(""));
                const auto plan = PlanExportAndroid(Request());
                ASSERT_FALSE(plan.has_value()) << "expected a refusal about " << part.data();
                EXPECT_NE(plan.error().find(part.data(), 0, part.size()), String::npos) << plan.error().c_str();
                EXPECT_EQ(ReadExportTree(_folder.PathOf("")), before);
            }

            /// The package folder below the project, whose links are resolved as the plan resolves them
            Path Output() const {
                const auto canonical = CanonicalPath(_project.View());
                EXPECT_TRUE(canonical.has_value());
                return Path(canonical ? *canonical : String()) / "dist" / "My Game-android-release";
            }

            TestTempFolder _folder{"export_android"};
            Path _contents{Path(_folder.PathOf("BagiEngine.app")) / "Contents"};
            Path _player{_contents / "Resources" / "android-player"};
            Path _project{Path(_folder.PathOf("project"))};
            /// Never the person's own folder
            Path _keys{Path(_folder.PathOf("keys"))};
            std::atomic<bool> _cancel{false};
            String _log;
        };

        Vector<String> Names(const ReadApk& apk) {
            Vector<String> names;
            for (const ReadEntry& entry : apk.entries) {
                names.push_back(entry.name);
            }
            return names;
        }

        String ContentOf(const ReadApk& apk, StringView name) {
            for (const ReadEntry& entry : apk.entries) {
                if (StringView(entry.name.data(), entry.name.size()) == name) {
                    return TextOf(entry.content);
                }
            }
            ADD_FAILURE() << "no entry " << name.data();
            return {};
        }

    }  // namespace

    TEST_F(ExportAndroidTest, TheBundleAndItsStampAreThoseTheScriptWrites) {
        const String text = ReadFile(ScriptTestFile("android_bundle_cases.json"));
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        for (const JsonView testCase : JsonView(tape, 0).Items()) {
            const String name = CaseText(testCase, "name");
            SCOPED_TRACE(name.c_str());
            const Path root = Path(_folder.PathOf("case"));
            RemoveDirectory(root);
            for (const StringView side : {StringView("player"), StringView("project")}) {
                String file;
                String content;
                for (const JsonMember member : testCase.Find(side)->Members()) {
                    ASSERT_TRUE(member.key.ReadText(file) && member.value.ReadText(content));
                    WriteFile(root / side / file, {content.data(), content.size()});
                }
            }
            const String target = CaseText(testCase, "target");
            const auto checkpoint = [] { return ExportOutcome{}; };

            const auto files = ListExportAndroidBundle(root / "player", root / "project");
            ASSERT_TRUE(files.has_value()) << files.error().c_str();
            const auto index = MakeExportBundleIndex({target.data(), target.size()}, *files, checkpoint);

            ASSERT_TRUE(index.has_value()) << index.error().c_str();
            String expected;
            for (const JsonView line : testCase.Find("index")->Items()) {
                String value;
                ASSERT_TRUE(line.ReadText(value));
                expected += value;
                expected.push_back('\n');
            }
            EXPECT_EQ(index->text, expected);
        }
    }

    TEST_F(ExportAndroidTest, AProjectOrAPackageThatCanGiveNoApkIsRefusedWithNothingWritten) {
        Project("config/fx/glow.shader", "<shader/>");
        ExpectRefused("a build of the engine can");
        RemoveFileIfPresent(_project / "config" / "fx" / "glow.shader");

        Project("android/app.json", "{\"icon\": 1}");
        ExpectRefused("app.json");
        RemoveFileIfPresent(_project / "android" / "app.json");

        // The player's manifest declares it, which only its rewrite sees
        Project("permissions.json", "{\"android\": {\"permissions\": [{\"name\": \"android.permission.VIBRATE\"}]}}");
        ExpectRefused("android.permission.VIBRATE is already declared");
        RemoveFileIfPresent(_project / "permissions.json");

        for (const StringView missing :
             {StringView("apk/classes.dex"), StringView("apk/resources.arsc"), StringView("apk/lib/arm64-v8a/libBagiPlayer.so"), StringView("apk/assets/THIRD_PARTY_NOTICES.txt")}) {
            SCOPED_TRACE(missing.data());
            const String text = ReadFile(_player / missing);
            RemoveFileIfPresent(_player / missing);
            EXPECT_FALSE(FindExportAndroidPlayer(_contents / "Resources").has_value());
            ExpectRefused(missing);
            WriteFile(_player / missing, text);
        }
        const String info = ReadFile(_player / "player.json");
        Player("player.json", "{\"format\": 1, \"version\": \"0.0.1\", \"target\": \"BagiPlayer\", \"abi\": \"arm64-v8a\"}");
        ExpectRefused("engine version '0.0.1'");
        Player("player.json", "{\"format\": 2}");
        ExpectRefused("layout");
        RemoveFileIfPresent(_player / "player.json");
        ExpectRefused("no Android player");
        Player("player.json", info);
        EXPECT_TRUE(FindExportAndroidPlayer(_contents / "Resources").has_value());

        const Path own = _keys;
        _keys = _project / "keys";
        ExpectRefused("cannot lie in the project");
        _keys = _project / "dist" / "My Game-android-release" / "keys";
        ExpectRefused("cannot lie in the output folder");
        _keys = own;
        WriteFile(_keys / kExportKeyName, "half");
        ExpectRefused("a signing key is both");
        RemoveFileIfPresent(_keys / kExportKeyName);

        Project("dist/My Game-android-release/letter.txt", "mine");
        ExpectRefused("is not empty and is no package");
    }

#ifdef PLATFORM_MACOS
    TEST_F(ExportAndroidTest, AnApkIsThePlayersWithTheProjectsManifestIconAndContent) {
        Project("android/app.json", "{\"package\": \"org.me.game\", \"versionCode\": 7, \"versionName\": \"7.0\", \"orientation\": \"portrait\"}");
        WriteSquarePng(_project / "android" / "icon.png", 48);
        Project("permissions.json", "{\"android\": {\"permissions\": [{\"name\": \"android.permission.CAMERA\"}]}}");
        Project("mobile/config/Own.xml", "a phone takes the engine's settings alone");
        Project("assets/scripts/a.luau", "if input:down('Jump') then end\nlocal x = input:axis(\"MoveX\")\n");
        const ExportTree before = ReadExportTree(_project);

        ASSERT_EQ(Export(), 0) << _log.c_str();

        const Path out = Output();
        EXPECT_EQ(ReadFile(out / "bagi-package.txt"), "My Game.apk\n");
        const ReadApk apk = ReadApkFile(ReadFileBytes(out / "My Game.apk"));
        ASSERT_EQ(apk.failure, "");
        const Vector<String> expected{"AndroidManifest.xml",
                                      "assets/THIRD_PARTY_NOTICES.txt",
                                      "assets/bagi/bagi-files.txt",
                                      "assets/bagi/bagi-package.txt",
                                      "assets/bagi/content/app/assets/art/hero.png",
                                      "assets/bagi/content/app/assets/scripts/a.luau",
                                      "assets/bagi/content/app/config/SceneConfig.xml",
                                      "assets/bagi/content/app/project.xml",
                                      "assets/bagi/content/engine/config/InputActions.xml",
                                      "assets/bagi/content/engine/config/shaders/Lit.shaderbin",
                                      "assets/bagi/content/platform/config/ApplicationConfig.xml",
                                      "classes.dex",
                                      "lib/arm64-v8a/libBagiPlayer.so",
                                      "res/mipmap-mdpi-v4/ic_launcher.png",
                                      "res/mipmap-xxhdpi-v4/ic_launcher.png",
                                      "resources.arsc"};
        ASSERT_EQ(Names(apk), expected);
        const String icon = ReadFile(_project / "android" / "icon.png");
        EXPECT_EQ(ContentOf(apk, "res/mipmap-mdpi-v4/ic_launcher.png"), icon);
        EXPECT_EQ(ContentOf(apk, "res/mipmap-xxhdpi-v4/ic_launcher.png"), icon);
        EXPECT_EQ(ContentOf(apk, "classes.dex"), "dex");
        EXPECT_EQ(ContentOf(apk, "assets/bagi/bagi-package.txt"), "BagiPlayer\n");

        const auto project = ReadExportProject(_project);
        ASSERT_TRUE(project.has_value());
        const auto settings = ReadExportAndroidSettings(*project);
        ASSERT_TRUE(settings.has_value());
        const auto manifest = RewriteExportAndroidManifest(ReadFileBytes(ScriptTestFile("android_manifest.bin")), *settings);
        ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
        EXPECT_EQ(ContentOf(apk, "AndroidManifest.xml"), TextOf(*manifest));

        const auto key = ExportSigningKey::Load(_keys);
        ASSERT_TRUE(key.has_value()) << key.error().c_str();
        EXPECT_EQ(apk.certificate, key->GetCertificate().der);
        EXPECT_TRUE(SystemVerifies(apk.certificate, apk.signedData, apk.signature));

        EXPECT_TRUE(Logged("== step 1/3: bundle\nwarning: no touch control for Jump, MoveX: on a phone nothing presses or moves them\n== step 2/3: key\nandroid: made your signing key in "))
            << _log.c_str();
        EXPECT_TRUE(Logged(": keep a copy of this folder")) << _log.c_str();
        const String stamp = ContentOf(apk, "assets/bagi/bagi-files.txt").substr(0, 12);
        EXPECT_TRUE(Logged(Format("apk: {} (", (out / "My Game.apk").View()))) << _log.c_str();
        EXPECT_TRUE(Logged(Format("content {}, org.me.game 7.0 (7))\n== export ok: {}\n", stamp, out.View()))) << _log.c_str();

        // The project is only read
        ExportTree after = ReadExportTree(_project);
        eastl::erase_if(after, [](const auto& file) { return StringView(file.first.data(), file.first.size()).starts_with("dist/"); });
        EXPECT_EQ(after, before);
    }

    TEST_F(ExportAndroidTest, TheNextExportSignsWithTheSameKeyAndAFailedOrCancelledOneKeepsThePackage) {
        ASSERT_EQ(Export(), 0) << _log.c_str();
        EXPECT_EQ(ContentOf(ReadApkFile(ReadFileBytes(Output() / "My Game.apk")), "res/mipmap-mdpi-v4/ic_launcher.png"), "SDL's");
        const Vector<uint8_t> key = ReadFileBytes(_keys / kExportKeyName);

        ASSERT_EQ(Export(), 0) << _log.c_str();
        EXPECT_TRUE(Logged("android: signing with your key in ")) << _log.c_str();
        EXPECT_EQ(ReadFileBytes(_keys / kExportKeyName), key);
        const ExportTree package = ReadExportTree(Output());

        auto plan = PlanExportAndroid(Request());
        ASSERT_TRUE(plan.has_value()) << plan.error().c_str();
        _cancel.store(true);
        EXPECT_EQ(Run(*plan), kExportExitCancelled);
        EXPECT_TRUE(Logged("== export cancelled\n")) << _log.c_str();
        EXPECT_EQ(ReadExportTree(Output()), package);
        _cancel.store(false);

        // Half a key by the time the run gets to it
        RemoveFileIfPresent(_keys / kExportCertificateName);
        EXPECT_EQ(Run(*plan), 1);
        EXPECT_TRUE(Logged("== export failed: ")) << _log.c_str();
        EXPECT_EQ(ReadExportTree(Output()), package);
        EXPECT_FALSE(GetFileInfo(Path(Format("{}.partial", Output().View()))).has_value());
    }

    TEST_F(ExportAndroidTest, TheLauncherRunsAnAndroidRequestAsTheApksExportOnItsThread) {
        const auto launcher = MakeExportLauncher();
        auto process = launcher->StartPackageExport(Request(), _folder.PathOf("export.log"));
        ASSERT_TRUE(process.has_value()) << process.error().c_str();

        Optional<int> code;
        ASSERT_TRUE(WaitUntil([&] { return (code = (*process)->Poll()).has_value(); }));

        EXPECT_EQ(code, 0);
        EXPECT_TRUE(GetFileInfo(Output() / "My Game.apk").has_value());
    }
#endif

}  // namespace BECore::Tests
