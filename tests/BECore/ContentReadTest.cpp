#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ContentRead.h>
#include <Common/EngineEnvironment.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>

namespace BECore::Tests {

    class ContentReadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        TestTempFolder _folder{"content_read"};
        ScopedContentMount _mount{_folder.Root()};
        const FileSystem& _fileSystem = CoreManager::GetFileSystem();
    };

    TEST_F(ContentReadTest, AMountedFileReadsAsBytesAndAsText) {
        _folder.Write("data.txt", "abc");
        const String path = _mount.VirtualPath("data.txt");

        const auto bytes = ReadContentBytes(_fileSystem, path, 3);
        ASSERT_TRUE(bytes.has_value());
        EXPECT_EQ(*bytes, (Vector<uint8_t>{'a', 'b', 'c'}));

        const auto text = ReadContentText(_fileSystem, path, 3);
        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(*text, "abc");
    }

    TEST_F(ContentReadTest, AMissingPathAndAnAbsolutePathOutsideTheContentAreNotAFile) {
        const TestTempFolder outside("content_read_outside");
        const String outsidePath = outside.Write("data.txt", "abc");

        for (const String& path : {_mount.VirtualPath("missing.txt"), outsidePath}) {
            SCOPED_TRACE(path.c_str());
            const auto bytes = ReadContentBytes(_fileSystem, path, 3);
            ASSERT_FALSE(bytes.has_value());
            EXPECT_EQ(bytes.error().failure, ContentReadFailure::NotAFile);
        }
    }

    TEST_F(ContentReadTest, AFileOverTheLimitIsUnreadableWithAReason) {
        _folder.Write("data.txt", "abcd");

        const auto text = ReadContentText(_fileSystem, _mount.VirtualPath("data.txt"), 3);
        ASSERT_FALSE(text.has_value());
        EXPECT_EQ(text.error().failure, ContentReadFailure::Unreadable);
        EXPECT_FALSE(text.error().reason.empty());
    }

    TEST_F(ContentReadTest, TheSentenceNamesWhatAndThePath) {
        EXPECT_EQ(DescribeContentReadError("the map", "a/b.png", {ContentReadFailure::NotAFile, {}}), "the map 'a/b.png' is not a file");
        EXPECT_EQ(DescribeContentReadError("the map", "a/b.png", {ContentReadFailure::Unreadable, "too big"}), "the map 'a/b.png' cannot be read: too big");
    }

}  // namespace BECore::Tests
