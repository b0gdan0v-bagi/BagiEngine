#include <BECore/FileSystem/AppRelease.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // The file names are literals on purpose: tools/changelog/ and tools/export/ write them, so a rename on one side only has to fail here

    TEST(AppReleaseTest, RootsWithoutAVersionFileGiveNone) {
        const TestTempFolder folder("AppReleaseNone");
        const Path root(folder.PathOf("app"));
        WriteFile(root / "CHANGELOG.md", "# Changelog\n");

        EXPECT_FALSE(FindAppRelease({root}).has_value());
    }

    TEST(AppReleaseTest, ARootGivesItsVersionAndItsChangelog) {
        const TestTempFolder folder("AppReleaseOne");
        const Path engine(folder.PathOf("engine"));
        const Path app(folder.PathOf("app"));
        WriteFile(app / "changelog/version.txt", "1.2.3\r\n");
        WriteFile(app / "CHANGELOG.md", "# Changelog\n");

        const auto release = FindAppRelease({engine, app});

        ASSERT_TRUE(release.has_value());
        EXPECT_EQ(release->version, "1.2.3");
        EXPECT_EQ(release->changelog.View(), (app / "CHANGELOG.md").View());
    }

    TEST(AppReleaseTest, TheHighestRootWithAVersionWins) {
        const TestTempFolder folder("AppReleaseTwo");
        const Path lower(folder.PathOf("lower"));
        const Path higher(folder.PathOf("higher"));
        WriteFile(lower / "changelog/version.txt", "1.0.0\n");
        WriteFile(lower / "CHANGELOG.md", "# Changelog\n");
        WriteFile(higher / "changelog/version.txt", "2.0.0\n");

        const auto release = FindAppRelease({lower, higher});

        ASSERT_TRUE(release.has_value());
        EXPECT_EQ(release->version, "2.0.0");
        // Never the changelog of another root's version
        EXPECT_TRUE(release->changelog.Empty());
    }

    TEST(AppReleaseTest, AMalformedVersionGivesNoneRatherThanALowerRootsOne) {
        const TestTempFolder folder("AppReleaseMalformed");
        const Path lower(folder.PathOf("lower"));
        const Path higher(folder.PathOf("higher"));
        WriteFile(lower / "changelog/version.txt", "1.0.0\n");
        WriteFile(higher / "changelog/version.txt", "2.0\n");

        EXPECT_FALSE(FindAppRelease({lower, higher}).has_value());
    }

}  // namespace BECore::Tests
