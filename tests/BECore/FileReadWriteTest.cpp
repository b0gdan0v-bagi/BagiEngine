#include <BECore/File/File.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Threading/Thread.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_timer.h>
#include <array>
#include <atomic>
#include <cstring>

namespace BECore::Tests {

    namespace {

        constexpr StringView kRawBytes{"a\0b\r\n\xFF\r", 7};
        constexpr size_t kBigFileBytes = 64 * 1024;
        constexpr size_t kScratchBound = 4096;

        Span<const uint8_t> AsBytes(StringView text) {
            return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
        }

        String AsText(const Vector<uint8_t>& bytes) {
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        bool Exists(const String& path) {
            return GetFileInfo(path).has_value();
        }

        /// The disk syncs of one write, which has to succeed
        uint64_t SyncsOf(FunctionRef<std::expected<void, String>()> write) {
            const uint64_t before = FileSyncCount();
            const auto written = write();
            EXPECT_TRUE(written.has_value()) << (written ? "" : written.error().c_str());
            return FileSyncCount() - before;
        }

    }  // namespace

    class FileReadWriteTest : public ::testing::Test {
    protected:
        TestTempFolder _folder{"BagiFileReadWriteTest"};
    };

    TEST_F(FileReadWriteTest, BytesRoundTripIncludingZeroAndLineEnds) {
        const String path = _folder.PathOf("raw.bin");

        ASSERT_TRUE(WriteFileAtomically(path, AsBytes(kRawBytes)).has_value());

        const auto bytes = BECore::ReadFileBytes(path);
        ASSERT_TRUE(bytes.has_value()) << bytes.error();
        EXPECT_EQ(AsText(*bytes), String(kRawBytes));
    }

    TEST_F(FileReadWriteTest, OnlyASyncedAtomicWriteSyncsTheDisk) {
        const String bytes = _folder.PathOf("bytes.bin");
        const String text = _folder.PathOf("text.txt");
        const auto content = [](const String& path) { return BECore::ReadTextFile(path).value_or(String{"<error>"}); };

        EXPECT_EQ(SyncsOf([&] { return WriteFileAtomically(bytes, AsBytes("default bytes")); }), 1u);
        EXPECT_EQ(SyncsOf([&] { return WriteFileAtomically(text, StringView{"default text"}); }), 1u);
        EXPECT_EQ(content(bytes), "default bytes");
        EXPECT_EQ(content(text), "default text");

        EXPECT_EQ(SyncsOf([&] { return WriteFileAtomically(bytes, AsBytes("synced bytes"), WriteDurability::Synced); }), 1u);
        EXPECT_EQ(SyncsOf([&] { return WriteFileAtomically(text, StringView{"synced text"}, WriteDurability::Synced); }), 1u);
        EXPECT_EQ(content(bytes), "synced bytes");
        EXPECT_EQ(content(text), "synced text");

        EXPECT_EQ(SyncsOf([&] { return WriteFileAtomically(bytes, AsBytes(kRawBytes), WriteDurability::Flushed); }), 0u);
        EXPECT_EQ(SyncsOf([&] { return WriteFileAtomically(text, StringView{"flushed text"}, WriteDurability::Flushed); }), 0u);
        EXPECT_EQ(content(bytes), String(kRawBytes));
        EXPECT_EQ(content(text), "flushed text");
    }

    TEST_F(FileReadWriteTest, EmptyFileReadsAsEmptyAndEmptyWriteMakesOne) {
        const String path = _folder.PathOf("empty.bin");

        ASSERT_TRUE(WriteFileAtomically(path, AsBytes({})).has_value());

        const auto info = GetFileInfo(path);
        ASSERT_TRUE(info.has_value());
        EXPECT_EQ(info->size, 0u);
        const auto bytes = BECore::ReadFileBytes(path);
        ASSERT_TRUE(bytes.has_value());
        EXPECT_TRUE(bytes->empty());
        const auto text = BECore::ReadTextFile(path);
        ASSERT_TRUE(text.has_value());
        EXPECT_TRUE(text->empty());
    }

    TEST_F(FileReadWriteTest, MissingFileAndFolderAreErrorsThatNameThePath) {
        const String missing = _folder.PathOf("missing.bin");
        const String folder = _folder.PathOf("folder");
        ASSERT_TRUE(CreateDirectories(folder).has_value());

        const auto fromMissing = BECore::ReadFileBytes(missing);
        const auto fromFolder = BECore::ReadTextFile(folder);

        ASSERT_FALSE(fromMissing.has_value());
        EXPECT_NE(fromMissing.error().find(missing.c_str()), String::npos) << fromMissing.error();
        ASSERT_FALSE(fromFolder.has_value());
        EXPECT_NE(fromFolder.error().find(folder.c_str()), String::npos) << fromFolder.error();
    }

    TEST_F(FileReadWriteTest, FileOverTheLimitIsRefusedAndTheLimitIsTheInclusiveBound) {
        const String path = _folder.Write("four.bin", "abcd");

        const auto over = BECore::ReadFileBytes(path, 3);
        const auto overText = BECore::ReadTextFile(path, 3);
        const auto exact = BECore::ReadFileBytes(path, 4);

        ASSERT_FALSE(over.has_value());
        EXPECT_NE(over.error().find("limit is 3"), String::npos) << over.error();
        EXPECT_NE(over.error().find('4'), String::npos) << over.error();
        EXPECT_FALSE(overText.has_value());
        ASSERT_TRUE(exact.has_value());
        EXPECT_EQ(AsText(*exact), "abcd");
    }

    TEST_F(FileReadWriteTest, TextKeepsLineEndsAndUtf8ByteForByte) {
        const String path = _folder.PathOf("text.txt");
        const StringView text = "line one\r\nстрока два é\n\r\n";

        ASSERT_TRUE(WriteFileAtomically(path, text).has_value());

        const auto read = BECore::ReadTextFile(path);
        ASSERT_TRUE(read.has_value()) << read.error();
        EXPECT_EQ(*read, String(text));
    }

    TEST_F(FileReadWriteTest, SuccessfulReplaceLeavesTheNewBytesAndNoTempFile) {
        const String path = _folder.Write("target.txt", "old content that is longer");

        ASSERT_TRUE(WriteFileAtomically(path, StringView{"new"}).has_value());

        EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "new");
        EXPECT_FALSE(Exists(Format("{}{}", path, kAtomicTempSuffix)));
    }

    TEST_F(FileReadWriteTest, TempPathThatIsAFolderFailsTheWriteAndKeepsTheOldFile) {
        const String path = _folder.Write("target.txt", "old");
        const String tempPath = Format("{}{}", path, kAtomicTempSuffix);
        ASSERT_TRUE(CreateDirectories(tempPath).has_value());

        for (const WriteDurability durability : {WriteDurability::Synced, WriteDurability::Flushed}) {
            SCOPED_TRACE(Format("{}", durability).c_str());
            const auto written = WriteFileAtomically(path, StringView{"new"}, durability);

            ASSERT_FALSE(written.has_value());
            EXPECT_NE(written.error().find("Cannot"), String::npos) << written.error();
            EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "old");
            const auto temp = GetFileInfo(tempPath);
            ASSERT_TRUE(temp.has_value());
            EXPECT_EQ(temp->kind, FileKind::Directory);
        }
    }

    // A downloaded project can hold a link at the temp name of a file that gets saved
    TEST_F(FileReadWriteTest, ALinkAtTheTempNameIsRemovedAndNothingIsWrittenThroughIt) {
        const String outside = _folder.PathOf("outside");
        const String kept = Format("{}/kept.txt", outside);
        const String missing = Format("{}/missing.txt", outside);
        const String path = Format("{}/target.txt", _folder.PathOf("inside"));
        const String temp = Format("{}{}", path, kAtomicTempSuffix);
        ASSERT_TRUE(WriteFileAtomically(kept, StringView{"kept"}).has_value());
        ASSERT_TRUE(CreateDirectories(_folder.PathOf("inside")).has_value());

        for (const String& linked : {kept, missing, outside}) {
            for (const WriteDurability durability : {WriteDurability::Synced, WriteDurability::Flushed}) {
                SCOPED_TRACE(Format("{} -> {}", durability, linked).c_str());
                CreateSymlink(Path(temp), Path(linked));
                ASSERT_TRUE(IsSymbolicLink(temp));

                const auto written = WriteFileAtomically(path, StringView{"new"}, durability);

                ASSERT_TRUE(written.has_value()) << written.error();
                EXPECT_FALSE(IsSymbolicLink(path));
                EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "new");
                EXPECT_FALSE(IsSymbolicLink(temp));
                EXPECT_FALSE(Exists(temp));
                EXPECT_EQ(BECore::ReadTextFile(kept).value_or(String{"<error>"}), "kept");
                EXPECT_FALSE(Exists(missing));
            }
        }
    }

    TEST_F(FileReadWriteTest, TargetThatIsAFolderFailsTheRenameAndLeavesNoTempFile) {
        const String path = _folder.PathOf("target");
        ASSERT_TRUE(CreateDirectories(path).has_value());

        for (const WriteDurability durability : {WriteDurability::Synced, WriteDurability::Flushed}) {
            SCOPED_TRACE(Format("{}", durability).c_str());
            const uint64_t before = FileSyncCount();
            const auto written = WriteFileAtomically(path, StringView{"new"}, durability);

            ASSERT_FALSE(written.has_value());
            EXPECT_NE(written.error().find(path.c_str()), String::npos) << written.error();
            // The rename is what failed, so a synced temp file was synced before it
            EXPECT_EQ(FileSyncCount() - before, durability == WriteDurability::Synced ? 1u : 0u);
            EXPECT_FALSE(Exists(Format("{}{}", path, kAtomicTempSuffix)));
            const auto target = GetFileInfo(path);
            ASSERT_TRUE(target.has_value());
            EXPECT_EQ(target->kind, FileKind::Directory);
        }
    }

    TEST_F(FileReadWriteTest, AtomicWriteReplacesAFileThatAReaderOfTheLayerHolds) {
        const String path = _folder.Write("target.txt", "old");
        auto held = File::Open(path, FileMode::Read);
        ASSERT_TRUE(held.has_value()) << held.error();

        const auto written = WriteFileAtomically(path, StringView{"new"});

        ASSERT_TRUE(written.has_value()) << written.error();
        Array<char, 8> buffer{};
        const auto count = held->Read(buffer.data(), buffer.size());
        ASSERT_TRUE(count.has_value()) << count.error();
        EXPECT_EQ(String(buffer.data(), *count), "old");
        EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "new");
        EXPECT_FALSE(Exists(Format("{}{}", path, kAtomicTempSuffix)));
    }

#ifdef _WIN32
    // SDL_IOFromFile does not let the file be replaced while it is open, like a scanner or another program that polls it
    TEST_F(FileReadWriteTest, AtomicWriteWaitsForAHolderThatLetsGo) {
        constexpr uint32_t kHoldMs = 20;  // longer than the first tries of the replace, far below the time it goes on trying
        // The engine stops trying after kReplaceRetryMs of File.cpp. A test thread that the machine kept from letting go for nearly that
        // long says nothing about the write, so an attempt that failed that way is made again
        constexpr uint64_t kNearRetryLimitMs = 900;
        constexpr int kAttempts = 5;
        for (int attempt = 1;; ++attempt) {
            const String path = _folder.Write("target.txt", "old");
            const String tempPath = Format("{}{}", path, kAtomicTempSuffix);
            SDL_IOStream* held = SDL_IOFromFile(path.c_str(), "rb");
            ASSERT_NE(held, nullptr) << SDL_GetError();

            std::expected<void, String> written;
            std::atomic<bool> done{false};
            const uint64_t heldSince = SDL_GetTicks();
            Thread writer("FileReadWriteTestWriter", [&] {
                written = WriteFileAtomically(path, StringView{"new"}, WriteDurability::Flushed);
                done = true;
            });
            const bool started = WaitUntil([&] { return done.load() || Exists(tempPath); });
            SDL_Delay(kHoldMs);
            const bool doneWhileHeld = done.load();
            SDL_CloseIO(held);
            const uint64_t heldMs = SDL_GetTicks() - heldSince;
            writer.join();

            if (!written.has_value() && heldMs >= kNearRetryLimitMs && attempt < kAttempts) {
                continue;
            }
            EXPECT_TRUE(started);
            EXPECT_FALSE(doneWhileHeld) << "the write did not wait for the holder";
            ASSERT_TRUE(written.has_value()) << written.error();
            EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "new");
            EXPECT_FALSE(Exists(tempPath));
            return;
        }
    }

    TEST_F(FileReadWriteTest, AtomicWriteGivesUpOnATargetThatStaysOpenAndKeepsItsContent) {
        const String path = _folder.Write("target.txt", "old");
        SDL_IOStream* held = SDL_IOFromFile(path.c_str(), "rb");
        ASSERT_NE(held, nullptr) << SDL_GetError();

        const auto written = WriteFileAtomically(path, StringView{"new"});
        SDL_CloseIO(held);

        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find(path.c_str()), String::npos) << written.error();
        EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "old");
        EXPECT_FALSE(Exists(Format("{}{}", path, kAtomicTempSuffix)));
    }
#endif

    TEST_F(FileReadWriteTest, WriteMakesTheFoldersAboveTheFile) {
        const String path = Format("{}/{}", _folder.PathOf("a"), "b/c/file.txt");

        ASSERT_TRUE(WriteFileAtomically(path, StringView{"deep"}).has_value());

        EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "deep");
    }

    TEST_F(FileReadWriteTest, NameWithNonAsciiCharactersWorks) {
        const String path = Format("{}/{}", _folder.PathOf("base"), "Файл_é/данные_é.txt");

        ASSERT_TRUE(WriteFileAtomically(path, StringView{"é"}).has_value());

        EXPECT_EQ(BECore::ReadTextFile(path).value_or(String{"<error>"}), "é");
    }

#ifndef _WIN32
    TEST_F(FileReadWriteTest, AWriteThroughALinkKeepsTheLinkAndRefusesOneThatLeadsNowhere) {
        const String target = _folder.Write("target.txt", "old");
        const String link = _folder.PathOf("link.txt");
        CreateSymlink(Path(link), Path(target));

        ASSERT_TRUE(WriteFileAtomicallyThroughLink(link, "new").has_value());

        EXPECT_TRUE(IsSymbolicLink(link));
        EXPECT_EQ(BECore::ReadTextFile(target).value_or(String{"<error>"}), "new");

        ASSERT_TRUE(RemoveFile(target).has_value());
        EXPECT_FALSE(WriteFileAtomicallyThroughLink(link, "lost").has_value());
        EXPECT_TRUE(IsSymbolicLink(link));
        EXPECT_FALSE(Exists(target));
    }
#endif

    // The tracker counts what the layer allocates; libc's FILE buffer and SDL's own stream are not part of the promise
    TEST_F(FileReadWriteTest, WholeFileReadMakesNoSecondCopy) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        const String path = _folder.PathOf("big.bin");
        const String content(kBigFileBytes, 'x');
        ASSERT_TRUE(WriteFileAtomically(path, StringView{content}).has_value());

        std::expected<Vector<uint8_t>, String> bytes;
        const AllocCount forBytes = CountAllocations([&] { bytes = BECore::ReadFileBytes(path); });
        std::expected<String, String> text;
        const AllocCount forText = CountAllocations([&] { text = BECore::ReadTextFile(path); });

        ASSERT_TRUE(bytes.has_value());
        ASSERT_TRUE(text.has_value());
        EXPECT_LT(forBytes.bytes, 2 * kBigFileBytes);
        EXPECT_LT(forText.bytes, 2 * kBigFileBytes);
    }

    TEST_F(FileReadWriteTest, ScratchReadGivesTheBytesOfTheHeapReadInArenaOrOnHeap) {
        const String small = _folder.PathOf("small.bin");
        const String empty = _folder.PathOf("empty.bin");
        const String exact = _folder.PathOf("exact.bin");
        const String over = _folder.PathOf("over.bin");
        const String exactContent(kScratchBound, 'a');
        const String overContent(kScratchBound + 1, 'b');
        ASSERT_TRUE(WriteFileAtomically(small, AsBytes(kRawBytes)).has_value());
        ASSERT_TRUE(WriteFileAtomically(empty, AsBytes({})).has_value());
        ASSERT_TRUE(WriteFileAtomically(exact, StringView{exactContent}).has_value());
        ASSERT_TRUE(WriteFileAtomically(over, StringView{overContent}).has_value());

        ScratchScope scratch;
        for (const auto& [path, onHeap] : {Pair<String, bool>{small, false}, {empty, false}, {exact, false}, {over, true}}) {
            const auto expected = BECore::ReadFileBytes(path);
            const auto scratchRead = ReadFileBytesScratch(path, scratch.GetArena(), kScratchBound);
            ASSERT_TRUE(expected.has_value() && scratchRead.has_value()) << path;
            EXPECT_EQ(scratchRead->IsOnHeap(), onHeap) << path;
            const Span<const uint8_t> bytes = scratchRead->Bytes();
            ASSERT_EQ(bytes.size(), expected->size()) << path;
            EXPECT_TRUE(bytes.empty() || std::memcmp(bytes.data(), expected->data(), bytes.size()) == 0) << path;
        }
    }

    TEST_F(FileReadWriteTest, ScratchReadOfAMissingFileNamesThePathAndOverTheLimitIsRefusedBeforeTheArenaIsAsked) {
        const String missing = _folder.PathOf("missing.bin");
        const String big = _folder.PathOf("big.bin");
        ASSERT_TRUE(WriteFileAtomically(big, StringView{String(kScratchBound, 'x')}).has_value());

        ScratchScope scratch;
        const size_t usedBefore = scratch.GetArena().GetBytesUsed();
        const auto none = ReadFileBytesScratch(missing, scratch.GetArena(), kScratchBound);
        ASSERT_FALSE(none.has_value());
        EXPECT_NE(none.error().find("missing.bin"), String::npos) << none.error();

        const auto refused = ReadFileBytesScratch(big, scratch.GetArena(), kScratchBound, kScratchBound - 1);
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("big.bin"), String::npos) << refused.error();
        EXPECT_EQ(scratch.GetArena().GetBytesUsed(), usedBefore);
    }

    TEST_F(FileReadWriteTest, ScratchReadOfASmallFileAllocatesNothingOnceTheArenaHasItsChunk) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        const String path = _folder.PathOf("small.bin");
        ASSERT_TRUE(WriteFileAtomically(path, AsBytes(kRawBytes)).has_value());
        {
            ScratchScope warm;  // the first chunk of the thread's arena is the arena's cost, not the read's
            static_cast<void>(ReadFileBytesScratch(path, warm.GetArena(), kScratchBound));
        }

        // SDL allocates the stream itself (counted by the tracker), so the bound is a read into a stack buffer: the bytes cost nothing more
        const AllocCount forStream = CountAllocations([&] {
            auto file = File::Open(path, FileMode::Read);
            ASSERT_TRUE(file.has_value());
            Array<uint8_t, kRawBytes.size()> buffer{};
            ASSERT_TRUE(file->Read(buffer.data(), buffer.size()).has_value());
        });
        AllocCount forScratch;
        {
            ScratchScope scratch;
            std::expected<ScratchFileBytes, String> read;
            forScratch = CountAllocations([&] { read = ReadFileBytesScratch(path, scratch.GetArena(), kScratchBound); });
            ASSERT_TRUE(read.has_value());
        }
        EXPECT_EQ(forScratch.count, forStream.count);
        EXPECT_EQ(forScratch.bytes, forStream.bytes);
    }

}  // namespace BECore::Tests
