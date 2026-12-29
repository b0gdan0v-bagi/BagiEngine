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
            WriteFile(bundle / "content/app/assets/b.png", "png");
            WriteFile(bundle / "bagi-files.txt", Format("{}\nbagi-package.txt\ncontent/engine/config/A.xml\ncontent/app/assets/b.png\n", stamp));
        }

    }  // namespace

    TEST(BundledContentTest, IndexGivesTheStampAndTheFilesInOrder) {
        const auto index = ParseBundleIndex("abc\r\nbagi-package.txt\ncontent/app/config/A.xml\n\n");

        ASSERT_TRUE(index.has_value());
        EXPECT_EQ(index->stamp, "abc");
        ASSERT_EQ(index->files.size(), 2u);
        EXPECT_EQ(index->files[0], "bagi-package.txt");
        EXPECT_EQ(index->files[1], "content/app/config/A.xml");
    }

    TEST(BundledContentTest, IndexRefusesAPathThatLeavesTheBundle) {
        for (const StringView line : {"/etc/passwd", "../x", "content/../../x", "content//x", "a\\b", "C:/x", "./x", "x/", "x/."}) {
            EXPECT_FALSE(ParseBundleIndex(Format("stamp\n{}\n", line)).has_value()) << line.data();
        }
        // The system would open the name cut at the NUL
        constexpr StringView kNulInName("stamp\na\0b\n", 10);
        EXPECT_FALSE(ParseBundleIndex(kNulInName).has_value());
        EXPECT_FALSE(ParseBundleIndex("").has_value());
        EXPECT_FALSE(ParseBundleIndex("\nfile\n").has_value());
    }

    TEST(BundledContentTest, IndexCutShortBeforeTheLineFeedKeepsNoCarriageReturn) {
        const auto index = ParseBundleIndex("abc\r\nname\r");

        ASSERT_TRUE(index.has_value());
        ASSERT_EQ(index->files.size(), 1u);
        EXPECT_EQ(index->files[0], "name");
    }

    TEST(BundledContentTest, FirstUnpackCopiesEveryFileAndTheIndex) {
        const TestTempFolder folder("BundledContentFirst");
        const Path source(folder.PathOf("apk"));
        const Path destination(folder.PathOf("storage"));
        WriteBundle(source, "one");

        ASSERT_TRUE(UnpackBundle(source, destination).has_value());

        EXPECT_EQ(ReadFile(destination / "content/engine/config/A.xml"), "<engine/>");
        EXPECT_EQ(ReadFile(destination / "content/app/assets/b.png"), "png");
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
        WriteFile(destination / "content/app/config/Old.xml", "<old/>");
        WriteBundle(source, "two");

        ASSERT_TRUE(UnpackBundle(source, destination).has_value());

        EXPECT_FALSE(GetFileInfo((destination / "content/app/config/Old.xml").View()).has_value());
        EXPECT_EQ(ReadFile(destination / "content/engine/config/A.xml"), "<engine/>");
    }

    TEST(BundledContentTest, MissingFileOfTheIndexFailsAndLeavesNoIndex) {
        const TestTempFolder folder("BundledContentMissing");
        const Path source(folder.PathOf("apk"));
        const Path destination(folder.PathOf("storage"));
        WriteBundle(source, "one");
        static_cast<void>(RemoveFile((source / "content/app/assets/b.png").View()));

        EXPECT_FALSE(UnpackBundle(source, destination).has_value());

        EXPECT_FALSE(GetFileInfo((destination / "bagi-files.txt").View()).has_value());
    }

    TEST(BundledContentTest, UnpackFolderIsNeverTheAssetFolder) {
        const Path storage("/storage");

        EXPECT_NE(BundleUnpackFolder(storage), storage / BundleLayout::kFolder);
        EXPECT_NE(BundleUnpackFolder(storage).Filename().View(), BundleLayout::kFolder);
        EXPECT_EQ(BundleUnpackFolder(storage).Parent(), storage);
    }

    TEST(BundledContentTest, StaleLegacyCopyIsRemovedBeforeTheUnpack) {
        const TestTempFolder folder("BundledContentLegacy");
        const Path source(folder.PathOf("apk"));
        const Path storage(folder.PathOf("storage"));
        WriteBundle(storage / BundleLayout::kFolder, "old");
        WriteFile(storage / BundleLayout::kFolder / "content/app/config/Old.xml", "<old/>");
        WriteBundle(source, "new");

        const auto unpacked = UnpackBundleIntoStorage(source, storage);

        ASSERT_TRUE(unpacked.has_value());
        EXPECT_EQ(*unpacked, storage / BundleLayout::kUnpackedFolder);
        EXPECT_FALSE(GetFileInfo((storage / BundleLayout::kFolder).View()).has_value());
        EXPECT_EQ(ReadFile(*unpacked / "bagi-files.txt"), ReadFile(source / "bagi-files.txt"));
        EXPECT_EQ(ReadFile(*unpacked / "content/engine/config/A.xml"), "<engine/>");
    }

    TEST(BundledContentTest, LegacyCopyThatIsAPlainFileIsRemovedToo) {
        const TestTempFolder folder("BundledContentLegacyFile");
        const Path source(folder.PathOf("apk"));
        const Path storage(folder.PathOf("storage"));
        WriteFile(storage / BundleLayout::kFolder, "not a folder");
        WriteBundle(source, "one");

        ASSERT_TRUE(UnpackBundleIntoStorage(source, storage).has_value());

        EXPECT_FALSE(GetFileInfo((storage / BundleLayout::kFolder).View()).has_value());
        EXPECT_TRUE(GetFileInfo((storage / BundleLayout::kUnpackedFolder / "bagi-files.txt").View()).has_value());
    }

    TEST(BundledContentTest, UpdateOverAnInstalledCopyUnpacksTheNewContent) {
        const TestTempFolder folder("BundledContentUpdate");
        const Path source(folder.PathOf("apk"));
        const Path storage(folder.PathOf("storage"));
        WriteBundle(source, "one");
        ASSERT_TRUE(UnpackBundleIntoStorage(source, storage).has_value());
        WriteBundle(source, "two");
        WriteFile(source / "content/engine/config/A.xml", "<changed/>");

        const auto unpacked = UnpackBundleIntoStorage(source, storage);

        ASSERT_TRUE(unpacked.has_value());
        EXPECT_EQ(ReadFile(*unpacked / "content/engine/config/A.xml"), "<changed/>");
    }

    TEST(BundledContentTest, SameBuildKeepsTheCopyAtTheNextStart) {
        const TestTempFolder folder("BundledContentRestart");
        const Path source(folder.PathOf("apk"));
        const Path storage(folder.PathOf("storage"));
        WriteBundle(source, "one");
        const auto first = UnpackBundleIntoStorage(source, storage);
        ASSERT_TRUE(first.has_value());
        WriteFile(*first / "content/engine/config/A.xml", "<edited/>");

        ASSERT_TRUE(UnpackBundleIntoStorage(source, storage).has_value());

        EXPECT_EQ(ReadFile(*first / "content/engine/config/A.xml"), "<edited/>");
    }

    TEST(BundledContentTest, UnpackRefusesItsSourceAsDestination) {
        const TestTempFolder folder("BundledContentOwnSource");
        const Path bundle(folder.PathOf("bundle"));
        WriteBundle(bundle, "one");

        EXPECT_FALSE(UnpackBundle(bundle, bundle).has_value());

        EXPECT_EQ(ReadFile(bundle / "content/engine/config/A.xml"), "<engine/>");
        EXPECT_EQ(ReadFile(bundle / "bagi-files.txt"), "one\nbagi-package.txt\ncontent/engine/config/A.xml\ncontent/app/assets/b.png\n");
    }

    TEST(BundledContentTest, DesktopHasNoMobileStorage) {
        EXPECT_TRUE(MobileAppStorage().Empty());
    }

}  // namespace BECore::Tests
