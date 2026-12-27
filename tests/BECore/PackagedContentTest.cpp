#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <SDL3/SDL_stdinc.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // The names are literals on purpose: tools/export/ writes them, so a rename on one side only has to fail here
        void WriteContent(const Path& package) {
            WriteFile(package / "content/engine/config/A.xml", "<engine/>");
            WriteFile(package / "content/app/config/A.xml", "<app/>");
        }

        /// BAGI_PACKAGE_USER_DIR set to @p value; what the run was started with comes back with the object
        class ScopedUserDirectoryVariable {
        public:
            explicit ScopedUserDirectoryVariable(const Path& value) {
                if (const char* previous = SDL_getenv(kPackageUserDirectoryVariable)) {
                    _previous = String(previous);
                }
                SDL_setenv_unsafe(kPackageUserDirectoryVariable, value.CStr(), 1);
            }

            ~ScopedUserDirectoryVariable() {
                if (_previous) {
                    SDL_setenv_unsafe(kPackageUserDirectoryVariable, _previous->c_str(), 1);
                } else {
                    SDL_unsetenv_unsafe(kPackageUserDirectoryVariable);
                }
            }

            ScopedUserDirectoryVariable(const ScopedUserDirectoryVariable&) = delete;
            ScopedUserDirectoryVariable& operator=(const ScopedUserDirectoryVariable&) = delete;

        private:
            Optional<String> _previous;
        };

    }  // namespace

    TEST(PackagedContentTest, MarkedFolderGivesItsContentWithTheAppAboveTheEngine) {
        const TestTempFolder folder("PackagedContentMarked");
        const Path package(folder.PathOf("package"));
        WriteContent(package);
        WriteFile(package / "bagi-package.txt", "Game\n");

        const auto roots = FindPackagedContentRoots(package);

        ASSERT_TRUE(roots.has_value());
        FileSystem files;
        files.AddContentRoot(roots->engine);
        files.AddContentRoot(roots->app);
        files.Initialize();
        const Vector<Path> layers = files.GetMountLayers(MountPoints::config);
        ASSERT_EQ(layers.size(), 2u);
        EXPECT_EQ(layers[0], AbsoluteNormalPath(package / "content/engine/config"));
        EXPECT_EQ(layers[1], AbsoluteNormalPath(package / "content/app/config"));
    }

    TEST(PackagedContentTest, EmptyFolderWithoutMarkerGivesNothing) {
        const TestTempFolder folder("PackagedContentEmpty");

        EXPECT_FALSE(FindPackagedContentRoots(Path(folder.PathOf("package"))).has_value());
    }

    TEST(PackagedContentTest, ContentFolderWithoutMarkerGivesNothing) {
        const TestTempFolder folder("PackagedContentUnmarked");
        const Path package(folder.PathOf("package"));
        WriteContent(package);

        EXPECT_FALSE(FindPackagedContentRoots(package).has_value());
    }

    TEST(PackagedContentTest, UnknownExecutableFolderIgnoresAMarkerInTheWorkingFolder) {
        const TestTempFolder folder("PackagedContentNoFolder");
        const Path package(folder.PathOf("package"));
        WriteFile(package / "bagi-package.txt", "Game\n");
        const ScopedCurrentDirectory workingFolder(package);

        EXPECT_FALSE(FindPackagedContentRoots(Path()).has_value());
    }

    TEST(PackagedContentTest, PlatformFolderIsTheTopRootOnlyWhenThePackageHasOne) {
        const TestTempFolder folder("PackagedContentPlatform");
        const Path package(folder.PathOf("package"));
        WriteContent(package);
        WriteFile(package / "bagi-package.txt", "Game\n");

        const auto withoutPlatform = FindPackagedContentRoots(package);
        ASSERT_TRUE(withoutPlatform.has_value());
        EXPECT_TRUE(withoutPlatform->platform.Empty());

        WriteFile(package / "content/platform/config/A.xml", "<platform/>");
        const auto withPlatform = FindPackagedContentRoots(package);
        ASSERT_TRUE(withPlatform.has_value());
        EXPECT_EQ(withPlatform->platform, package / "content/platform");
    }

    TEST(PackagedContentTest, OnlyTheMarkersSecondLineTellsTheKindOfThePackage) {
        const TestTempFolder folder("PackagedContentKind");
        const Path package(folder.PathOf("package"));
        const auto read = [&](StringView marker) {
            WriteFile(package / "bagi-package.txt", marker);
            return Require(FindPackagedContentRoots(package));
        };

        EXPECT_TRUE(read("Game\neditor\n").editor);
        EXPECT_TRUE(read("Game.exe\r\neditor\r\n").editor);
        EXPECT_FALSE(read("Game\neditor\n").perAppWrites);

        const PackagedContentRoots bundle = read("Game\r\napp\r\n");
        EXPECT_TRUE(bundle.perAppWrites);
        EXPECT_FALSE(bundle.editor);
        EXPECT_EQ(bundle.program, "Game");

        const PackagedContentRoots windows = read("Game.exe\napp\n");
        EXPECT_TRUE(windows.perAppWrites);
        EXPECT_EQ(windows.program, "Game.exe");

        for (const StringView flat : {"Game\n", "editor\n", "app\n"}) {
            const PackagedContentRoots roots = read(flat);
            EXPECT_FALSE(roots.editor) << String(flat).c_str();
            EXPECT_FALSE(roots.perAppWrites) << String(flat).c_str();
        }
    }

    TEST(PackagedContentTest, TheMarkersThirdLineSwitchesTheEditorSwitchOff) {
        const TestTempFolder folder("PackagedContentSwitch");
        const Path package(folder.PathOf("package"));
        const auto read = [&](StringView marker) {
            WriteFile(package / "bagi-package.txt", marker);
            return Require(FindPackagedContentRoots(package));
        };

        for (const StringView marker : {"Game\napp\nno-editor-switch\n", "Game\r\napp\r\nno-editor-switch\r\n"}) {
            const PackagedContentRoots roots = read(marker);
            EXPECT_TRUE(roots.noEditorSwitch) << String(marker).c_str();
            EXPECT_TRUE(roots.perAppWrites) << String(marker).c_str();
        }
        for (const StringView marker : {"Game\napp\n", "Game\napp\nother\n", "Game\nno-editor-switch\n"}) {
            EXPECT_FALSE(read(marker).noEditorSwitch) << String(marker).c_str();
        }
    }

    TEST(PackagedContentTest, TheUserFolderIsNamedAfterTheProgramWithoutItsExtension) {
        EXPECT_EQ(PackageApplicationName("Game.exe"), "Game");
        EXPECT_EQ(PackageApplicationName("Game.EXE"), "Game");
        EXPECT_EQ(PackageApplicationName("Game"), "Game");
        EXPECT_EQ(PackageApplicationName("Game.exe.exe"), "Game.exe");
        EXPECT_EQ(PackageApplicationName(".exe"), ".exe");
        EXPECT_EQ(PackageApplicationName(""), "");
    }

    TEST(PackagedContentTest, AnotherEditorThanThePlainOneHasAUserFolderOfItsOwn) {
        EXPECT_EQ(EditorApplicationName("BagiPlayer"), kEditorUserApplication);
        EXPECT_EQ(EditorApplicationName("BagiPlayer.exe"), kEditorUserApplication);
        EXPECT_EQ(EditorApplicationName("Game.exe"), "Game Editor");
    }

    TEST(PackagedContentTest, TheRootAndTheFoldersOfThePackageAreNoWorkingFolder) {
        const TestTempFolder folder("PackagedContentWorking");
        const Path package(folder.PathOf("package"));
        const Path below = package / "content/engine";
        const Path sibling(folder.PathOf("package-projects"));
        MakeDirectory(below);
        MakeDirectory(sibling);

        EXPECT_TRUE(MustLeaveWorkingFolder(Path("/"), package));
        EXPECT_TRUE(MustLeaveWorkingFolder(package, package));
        // SDL_GetBasePath ends the folder with a separator
        EXPECT_TRUE(MustLeaveWorkingFolder(package, Path(Format("{}/", package.View()))));
        EXPECT_TRUE(MustLeaveWorkingFolder(below, package));
        EXPECT_TRUE(MustLeaveWorkingFolder(sibling / ".." / "package", package));
        EXPECT_FALSE(MustLeaveWorkingFolder(sibling, package));
        EXPECT_FALSE(MustLeaveWorkingFolder(package.Parent(), package));
        EXPECT_FALSE(MustLeaveWorkingFolder(sibling, Path()));
    }

    TEST(PackagedContentTest, WriteOfAPackageFileLandsInTheUserFolderOfAnEditorPackage) {
        const TestTempFolder folder("PackagedContentOverlay");
        const Path package(folder.PathOf("package"));
        const Path user(folder.PathOf("user"));
        WriteContent(package);
        FileSystem files;
        files.AddContentRoot(package / "content/engine");
        files.AddContentRoot(package / "content/app");
        ASSERT_TRUE(files.SetContentOverlay(PackageNoProjectOverlay(user)).has_value());
        files.Initialize();

        const Path written = files.WriteTarget(files.ResolvePath("config/A.xml"));

        EXPECT_TRUE(written.IsUnder(AbsoluteNormalPath(user))) << written.CStr();
    }

    TEST(PackagedContentTest, TheVariableReplacesTheUserFolderOfAnEditorAndOfAGame) {
        const TestTempFolder folder("PackagedContentUser");
        const Path user(folder.PathOf("user"));
        const ScopedUserDirectoryVariable variable(user);

        EXPECT_EQ(PackageUserDirectory(), AbsoluteNormalPath(user));
        EXPECT_EQ(PackageUserDirectory("Game"), AbsoluteNormalPath(user));
    }

}  // namespace BECore::Tests
