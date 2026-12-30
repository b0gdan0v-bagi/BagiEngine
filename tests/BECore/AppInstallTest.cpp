#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/AppUpdate/AppBundle.h>
#include <Widgets/EditorLayout/AppUpdate/AppInstall.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kProgramId = "dev.bagiz.test";
        constexpr StringView kOwnRequirement = "identifier \"dev.bagiz.test\"";
        constexpr uint64_t kInstalledBuild = 5;
        constexpr uint64_t kOfferedBuild = 7;

#if defined(PLATFORM_MACOS)
        constexpr bool kHasMacTools = true;
#else
        constexpr bool kHasMacTools = false;
#endif

        void RunTheTool(Span<const StringView> argv) {
            const auto done = RunSystemTool(argv);
            EXPECT_TRUE(done.has_value()) << (done ? "" : done.error().c_str());
        }

        class AppInstallTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeEmptyDirectory(_root);
            }

            void TearDown() override {
                RemoveDirectory(_root);
            }

            /// A program that does nothing as an app in @p folder, signed ad hoc with a resource under its seal
            Path MakeApp(StringView folder, StringView name, StringView identifier, uint64_t build) {
                const Path app = _root / folder / Format("{}.app", name);
                const Path program = app / "Contents" / "MacOS" / "Tool";
                MakeDirectory(program.Parent());
                const StringView copy[] = {"/bin/cp", "/usr/bin/true", program.View()};
                RunTheTool(copy);
                WriteFile(app / "Contents" / "Info.plist", Format("<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>"
                                                                  "<key>CFBundleIdentifier</key><string>{}</string><key>CFBundleVersion</key><string>{}</string>"
                                                                  "<key>CFBundleExecutable</key><string>Tool</string><key>CFBundlePackageType</key><string>APPL</string></dict></plist>",
                                                                  identifier, build));
                WriteFile(app / "Contents" / "Resources" / "data.txt", "sealed");
                const StringView sign[] = {"/usr/bin/codesign", "--force", "--sign", "-", app.View()};
                RunTheTool(sign);
                return app;
            }

            /// The zip `tools/export` makes of an app, or with @p keepParent false of the contents of a folder
            Path Zip(const Path& source, StringView name, bool keepParent = true) {
                const Path zip = _root / name;
                const StringView with[] = {"/usr/bin/ditto", "-c", "-k", "--keepParent", source.View(), zip.View()};
                const StringView without[] = {"/usr/bin/ditto", "-c", "-k", source.View(), zip.View()};
                RunTheTool(keepParent ? Span<const StringView>(with) : Span<const StringView>(without));
                return zip;
            }

            /// The installed app, under a name the person gave it
            Path MakeInstalled() {
                return MakeApp("installed", "Renamed", kProgramId, kInstalledBuild);
            }

            AppUpdatePackage Package(const Path& app, const Path& archive, uint64_t offered, StringView requirement) {
                const auto staging = MakeStagingFolder(app);
                EXPECT_TRUE(staging.has_value());
                return AppUpdatePackage{.app = app, .archive = archive, .staging = staging.value_or(Path()), .build = offered, .requirement = String(requirement)};
            }

            /// Stages @p archive over the installed app and expects a refusal that says @p reason and leaves nothing behind
            void ExpectRefusal(const Path& app, const Path& archive, StringView reason, uint64_t offered = kOfferedBuild, StringView requirement = kOwnRequirement) {
                const AppUpdatePackage package = Package(app, archive, offered, requirement);
                const auto staged = StageAppUpdate(package);
                ASSERT_FALSE(staged.has_value()) << "accepted: " << reason.data();
                EXPECT_NE(StringView(staged.error()).find(reason), StringView::npos) << staged.error().c_str();
                EXPECT_FALSE(PathExists(package.staging));
            }

            const Path _root = TestTempDirectory("AppInstall");
        };

    }  // namespace

    TEST(AppBundleTest, FindsTheBundleOfAProgram) {
        const Optional<Path> app = FindAppBundle("/Applications/My Editor.app/Contents/MacOS/BagiEngine");
        ASSERT_TRUE(app.has_value());
        EXPECT_EQ(app->View(), StringView("/Applications/My Editor.app"));

        for (const StringView program :
             {"/work/build/bin/BagiEngine", "/x/Editor.app/Contents/Resources/Tool", "/x/Editor.app/MacOS/Tool", "/x/Editor/Contents/MacOS/Tool", "/x/Editor.app/Contents/MacOS/sub/Tool"}) {
            EXPECT_FALSE(FindAppBundle(program).has_value()) << program.data();
        }
        EXPECT_FALSE(FindRunningAppBundle().has_value());  // the test executable is in no bundle
    }

    TEST_F(AppInstallTest, ACopyThatCannotBeRenamedIsNotReplaced) {
        EXPECT_TRUE(FindReplaceRefusal("/private/var/folders/x/AppTranslocation/1234/d/Editor.app").has_value());
        if (!kHasMacTools) {
            GTEST_SKIP() << "writability is asked on macOS only";
        }
        const Path folder = _root / "apps";
        const Path app = folder / "Editor.app";
        MakeDirectory(app);
        EXPECT_FALSE(FindReplaceRefusal(app).has_value());

        for (const Path& locked : {folder, app}) {
            const StringView lock[] = {"/bin/chmod", "555", locked.View()};
            const StringView unlock[] = {"/bin/chmod", "755", locked.View()};
            RunTheTool(lock);
            EXPECT_TRUE(FindReplaceRefusal(app).has_value()) << locked.CStr();
            RunTheTool(unlock);
        }
    }

    TEST_F(AppInstallTest, AnAdHocCopyHasNothingToHoldAnUpdateAgainst) {
        if (!kHasMacTools) {
            GTEST_SKIP() << "needs codesign";
        }
        const Path app = MakeInstalled();
        const auto requirement = ReadUpdateRequirement(app);
        ASSERT_FALSE(requirement.has_value());
        EXPECT_NE(StringView(requirement.error()).find("certificate"), StringView::npos) << requirement.error().c_str();
    }

    TEST(AppInstallNameTest, ArchiveNamesStayInsideTheirFolder) {
        for (const StringView name : {"BagiEngine.app/", "BagiEngine.app/Contents/MacOS/BagiEngine", "a/..b/c..", "a//b", "./a"}) {
            EXPECT_TRUE(IsSafeArchiveName(name)) << name.data();
        }
        for (const StringView name : {"", "/etc/passwd", "..", "../a", "a/../../b", "a/..", "BagiEngine.app/.."}) {
            EXPECT_FALSE(IsSafeArchiveName(name)) << name.data();
        }
    }

    TEST_F(AppInstallTest, StagesACheckedBuildBesideTheApp) {
        if (!kHasMacTools) {
            GTEST_SKIP() << "needs ditto and codesign";
        }
        const Path app = MakeInstalled();
        const Path zip = Zip(MakeApp("release", "BagiEngine", kProgramId, kOfferedBuild), "new.zip");

        const AppUpdatePackage package = Package(app, zip, kOfferedBuild, kOwnRequirement);
        const auto staged = StageAppUpdate(package);
        ASSERT_TRUE(staged.has_value()) << staged.error().c_str();
        EXPECT_EQ(package.staging.Parent(), app.Parent());
        EXPECT_TRUE(staged->IsUnder(package.staging));
        const auto build = ReadBundleValue(*staged, "CFBundleVersion");
        ASSERT_TRUE(build.has_value()) << build.error().c_str();
        EXPECT_EQ(*build, String("7"));
        EXPECT_EQ(ReadBundleValue(app, "CFBundleVersion").value_or(String()), String("5"));  // staging installs nothing
        RemoveStagingFolder(package.staging);
    }

    TEST_F(AppInstallTest, RefusesAnyOtherBuild) {
        if (!kHasMacTools) {
            GTEST_SKIP() << "needs ditto and codesign";
        }
        const Path app = MakeInstalled();

        const Path other = Zip(MakeApp("other", "BagiEngine", "dev.bagiz.other", kOfferedBuild), "other.zip");
        ExpectRefusal(app, other, "dev.bagiz.other", kOfferedBuild, "identifier \"dev.bagiz.other\"");

        const Path same = Zip(MakeApp("same", "BagiEngine", kProgramId, kInstalledBuild), "same.zip");
        ExpectRefusal(app, same, "not above", kInstalledBuild);

        const Path offered = Zip(MakeApp("offered", "BagiEngine", kProgramId, kOfferedBuild), "offered.zip");
        ExpectRefusal(app, offered, "the offer was", kOfferedBuild + 1);
        ExpectRefusal(app, offered, "not signed as", kOfferedBuild, "identifier \"dev.bagiz.someone\"");

        const Path changed = MakeApp("changed", "BagiEngine", kProgramId, kOfferedBuild);
        WriteFile(changed / "Contents" / "Resources" / "data.txt", "replaced");
        ExpectRefusal(app, Zip(changed, "changed.zip"), "not signed as");

        MakeApp("two", "BagiEngine", kProgramId, kOfferedBuild);
        MakeApp("two", "Extra", kProgramId, kOfferedBuild);
        ExpectRefusal(app, Zip(_root / "two", "two.zip", false), "2 apps");

        WriteFile(_root / "broken.zip", "not a zip");
        ExpectRefusal(app, _root / "broken.zip", "zipinfo");
    }

    TEST_F(AppInstallTest, SwapsTwoFoldersAndPutsTheOldOneBack) {
        const Path app = _root / "Editor.app";
        const Path staging = _root / "staging";
        const Path candidate = staging / "unpacked" / "BagiEngine.app";
        WriteFile(app / "build.txt", "old");
        MakeDirectory(staging);

        const auto failed = SwapApp(app, candidate, staging);  // no candidate: the second rename fails
        ASSERT_FALSE(failed.has_value());
        EXPECT_FALSE(failed.error().oldAppStaged);
        EXPECT_EQ(ReadFile(app / "build.txt"), String("old"));

        WriteFile(candidate / "build.txt", "new");
        const auto swapped = SwapApp(app, candidate, staging);
        ASSERT_TRUE(swapped.has_value()) << swapped.error().message.c_str();
        EXPECT_EQ(ReadFile(app / "build.txt"), String("new"));
        EXPECT_EQ(ReadFile(staging / "old.app" / "build.txt"), String("old"));
    }

    TEST_F(AppInstallTest, RemovesTheStagingFoldersBesideTheAppAndNothingElse) {
        const Path folder = _root / "apps";
        const Path app = folder / "Editor.app";
        WriteFile(app / "build.txt", "installed");

        const auto made = MakeStagingFolder(app);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        const Path swapped = folder / ".Editor.update-0123abcd";
        WriteFile(swapped / "old.app" / "build.txt", "old");

        const Path others[] = {folder / ".Other.update-0123abcd", folder / ".Editor.update-0123abc", folder / ".Editor.update-0123abcde", folder / ".Editor.update-0123abcg",
                               folder / "Editor.update-0123abcd"};
        for (const Path& other : others) {
            WriteFile(other / "kept.txt", "kept");
        }
        const Path file = folder / ".Editor.update-89abcdef";
        WriteFile(file, "a file");
#if !defined(PLATFORM_WINDOWS)
        const Path target = _root / "elsewhere";
        WriteFile(target / "kept.txt", "kept");
        const Path link = folder / ".Editor.update-00000000";
        CreateSymlink(link, target);
#endif

        RemoveLeftoverStagingFolders(app);

        EXPECT_FALSE(PathExists(*made));
        EXPECT_FALSE(PathExists(swapped));
        for (const Path& other : others) {
            EXPECT_TRUE(PathExists(other / "kept.txt")) << other.CStr();
        }
        EXPECT_TRUE(IsFile(file));
        EXPECT_EQ(ReadFile(app / "build.txt"), String("installed"));
#if !defined(PLATFORM_WINDOWS)
        EXPECT_TRUE(IsSymbolicLink(link));
        EXPECT_TRUE(PathExists(target / "kept.txt"));
#endif
    }

}  // namespace BECore::Tests
