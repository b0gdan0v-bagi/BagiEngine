#include <BECore/File/File.h>
#include <BECore/FileSystem/BundledContent.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // The names are literals on purpose: tools/mobile/android_apk.py writes them, so a rename on one side only has to fail here
        void WriteBundle(const Path& bundle, StringView stamp) {
            WriteFile(bundle / "bagi-package.txt", "Game\n");
            WriteFile(bundle / "content/engine/config/A.xml", "<engine/>");
            WriteFile(bundle / "content/game/assets/b.png", "png");
            WriteFile(bundle / "bagi-files.txt", Format("{}\nbagi-package.txt\ncontent/engine/config/A.xml\ncontent/game/assets/b.png\n", stamp));
        }

    }  // namespace

    TEST(BundledContentTest, IndexGivesTheStampAndTheFilesInOrder) {
        const auto index = ParseBundleIndex("abc\r\nbagi-package.txt\ncontent/game/config/A.xml\n\n");

        ASSERT_TRUE(index.has_value());
        EXPECT_EQ(index->stamp, "abc");
        ASSERT_EQ(index->files.size(), 2u);
        EXPECT_EQ(index->files[0], "bagi-package.txt");
        EXPECT_EQ(index->files[1], "content/game/config/A.xml");
    }

    TEST(BundledContentTest, IndexRefusesAPathThatLeavesTheBundle) {
        for (const StringView line : {"/etc/passwd", "../x", "content/../../x", "content//x", "a\\b", "C:/x", "./x"}) {
            EXPECT_FALSE(ParseBundleIndex(Format("stamp\n{}\n", line)).has_value()) << line.data();
        }
        EXPECT_FALSE(ParseBundleIndex("").has_value());
        EXPECT_FALSE(ParseBundleIndex("\nfile\n").has_value());
    }

    TEST(BundledContentTest, FirstUnpackCopiesEveryFileAndTheIndex) {
        const TestTempFolder folder("BundledContentFirst");
        const Path source(folder.PathOf("apk"));
        const Path destination(folder.PathOf("storage"));
        WriteBundle(source, "one");

        ASSERT_TRUE(UnpackBundle(source, destination).has_value());

        EXPECT_EQ(ReadFile(destination / "content/engine/config/A.xml"), "<engine/>");
        EXPECT_EQ(ReadFile(destination / "content/game/assets/b.png"), "png");
        EXPECT_EQ(ReadFile(destination / "bagi-files.txt"), ReadFile(source / "bagi-files.txt"));
    }

    TEST(BundledContentTest, SameIndexLeavesTheCopyAlone) {
        const TestTempFolder folder("BundledContentSame");
        const Path source(folder.PathOf("apk"));
        const Path destination(folder.PathOf("storage"));
        WriteBundle(source, "one");
        ASSERT_TRUE(UnpackBundle(source, destination).has_value());
        WriteFile(destination / "content/engine/config/A.xml", "<edited/>");

        ASSERT_TRUE(UnpackBundle(source, destination).has_value());

        EXPECT_EQ(ReadFile(destination / "content/engine/config/A.xml"), "<edited/>");
    }

    TEST(BundledContentTest, OtherIndexReplacesTheCopyAndDropsFilesTheBuildNoLongerHas) {
        const TestTempFolder folder("BundledContentOther");
        const Path source(folder.PathOf("apk"));
        const Path destination(folder.PathOf("storage"));
        WriteBundle(source, "one");
        ASSERT_TRUE(UnpackBundle(source, destination).has_value());
        WriteFile(destination / "content/game/config/Old.xml", "<old/>");
        WriteBundle(source, "two");

        ASSERT_TRUE(UnpackBundle(source, destination).has_value());

        EXPECT_FALSE(GetFileInfo((destination / "content/game/config/Old.xml").View()).has_value());
        EXPECT_EQ(ReadFile(destination / "content/engine/config/A.xml"), "<engine/>");
    }

    TEST(BundledContentTest, MissingFileOfTheIndexFailsAndLeavesNoIndex) {
        const TestTempFolder folder("BundledContentMissing");
        const Path source(folder.PathOf("apk"));
        const Path destination(folder.PathOf("storage"));
        WriteBundle(source, "one");
        static_cast<void>(RemoveFile((source / "content/game/assets/b.png").View()));

        EXPECT_FALSE(UnpackBundle(source, destination).has_value());

        EXPECT_FALSE(GetFileInfo((destination / "bagi-files.txt").View()).has_value());
    }

    TEST(BundledContentTest, DesktopHasNoMobileStorage) {
        EXPECT_TRUE(MobileAppStorage().Empty());
    }

}  // namespace BECore::Tests
