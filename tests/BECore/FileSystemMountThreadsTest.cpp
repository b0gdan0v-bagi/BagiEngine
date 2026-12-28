#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Save/SaveGame.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <atomic>
#include <type_traits>

namespace BECore::Tests {

    static_assert(std::is_copy_constructible_v<FileSystem> && std::is_copy_assignable_v<FileSystem>, "FileSystem is a stable public class: its lock must not take the copy away");

#if !BE_SINGLE_THREAD

    namespace {

        constexpr int kReaderCount = 3;

        /// Runs @p read over and over in several threads while @p write runs; @p write starts when every reader has made a first pass
        void ReadWhile(FunctionRef<void()> read, FunctionRef<void()> write) {
            std::atomic<int> started{0};
            std::atomic<bool> written{false};
            Vector<Thread> readers;
            readers.reserve(kReaderCount);
            for (int i = 0; i < kReaderCount; ++i) {
                readers.emplace_back("Mount reader", [&] {
                    read();
                    started.fetch_add(1);
                    while (!written.load()) {
                        read();
                    }
                });
            }
            EXPECT_TRUE(WaitUntil([&] { return started.load() == kReaderCount; }));
            write();
            written.store(true);
            for (Thread& reader : readers) {
                reader.join();
            }
        }

    }  // namespace

    TEST(FileSystemMountThreadsTest, LookupsKeepTheirAnswersWhileOtherMountPointsComeAndGo) {
        // Enough names to make the mount table grow under the readers
        constexpr int kOtherMounts = 64;
        constexpr int kRounds = 8;

        const TestTempFolder folder("BagiMountThreadsTest");
        const Path base = folder.Root().LexicallyNormal();
        const Path lower = base / "lower";
        const Path upper = base / "upper";
        const Path overlay = base / "overlay";
        WriteFile(lower / "file.txt", "x");
        MakeDirectory(upper);

        FileSystem fs;
        ASSERT_TRUE(fs.SetContentOverlay(overlay).has_value());
        // Not under a content root, so only the mount table can answer for it
        const PoolString steady = "steady"_intern;
        ASSERT_TRUE(fs.Mount(steady, lower));
        ASSERT_TRUE(fs.Mount(steady, upper));

        Vector<PoolString> others;
        for (int i = 0; i < kOtherMounts; ++i) {
            others.push_back(PoolString::Intern(Format("other{}", i)));
        }
        const Vector<PoolString> listed{"steady/file.txt"_intern};
        const Vector<Path> layers{lower, upper};
        const Array<StringView, 1> extensions{".txt"};

        std::atomic<int> wrong{0};
        ReadWhile(
            [&] {
                const bool right = fs.ResolvePath("steady/file.txt") == lower / "file.txt" && fs.ResolveContentPath((lower / "file.txt").View()) == lower / "file.txt" &&
                                   fs.Exists("steady/file.txt") && fs.GetMountedPath(steady) == upper && fs.GetMountLayers(steady) == layers &&
                                   fs.PathInTopLayer("steady/file.txt") == upper / "file.txt" && fs.FindInTopLayer(steady, "file.txt") == lower / "file.txt" &&
                                   fs.EnumerateFiles(steady, extensions) == listed && fs.WriteTarget(lower / "file.txt") == overlay / "steady" / "file.txt";
                if (!right) {
                    wrong.fetch_add(1);
                }
            },
            [&] {
                for (int round = 0; round < kRounds; ++round) {
                    for (const PoolString name : others) {
                        EXPECT_TRUE(fs.Mount(name, upper));
                    }
                    for (const PoolString name : others) {
                        fs.Unmount(name);
                    }
                }
            });

        EXPECT_EQ(wrong.load(), 0);
    }

    TEST(FileSystemMountThreadsTest, SaveFolderMayBeSetWhileAssetsAreResolved) {
        constexpr int kRounds = 100;

        const TestTempFolder folder("BagiMountThreadsTest");
        const Path base = folder.Root().LexicallyNormal();
        const Path root = base / "content";
        const Path first = base / "first";
        const Path second = base / "second";
        WriteFile(root / "assets" / "file.txt", "x");

        FileSystem fs;
        fs.AddContentRoot(root);
        fs.Initialize();
        SaveGameService saves(fs);

        std::atomic<int> wrong{0};
        ReadWhile(
            [&] {
                if (fs.ResolvePath("assets/file.txt") != root / "assets" / "file.txt" || fs.GetMountedPath(MountPoints::assets) != root / "assets") {
                    wrong.fetch_add(1);
                }
            },
            [&] {
                for (int round = 0; round < kRounds; ++round) {
                    EXPECT_TRUE(saves.Initialize(first));
                    EXPECT_TRUE(saves.Initialize(second));
                }
            });

        EXPECT_EQ(wrong.load(), 0);
        const Vector<uint8_t> bytes{1, 2, 3};
        ASSERT_TRUE(saves.WriteSlot("slot", bytes).has_value());
        EXPECT_TRUE(GetFileInfo((second / "slot.save").View()).has_value());
        const auto read = saves.ReadSlot("slot");
        ASSERT_TRUE(read.has_value()) << read.error().detail;
        EXPECT_EQ(*read, bytes);
        EXPECT_EQ(fs.GetMountLayers(SaveMount::point), Vector<Path>{second});
    }

#endif

}  // namespace BECore::Tests
