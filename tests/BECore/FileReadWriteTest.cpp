#include <BECore/File/File.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Threading/Thread.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/ScopedPipe.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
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

    TEST_F(FileReadWriteTest, TargetThatIsAFolderFailsTheRenameAndLeavesNoTempFile) {
        const String path = _folder.PathOf("target");
        ASSERT_TRUE(CreateDirectories(path).has_value());

        for (const WriteDurability durability : {WriteDurability::Synced, WriteDurability::Flushed}) {
            SCOPED_TRACE(Format("{}", durability).c_str());
            const auto written = WriteFileAtomically(path, StringView{"new"}, durability);

            ASSERT_FALSE(written.has_value());
            EXPECT_NE(written.error().find(path.c_str()), String::npos) << written.error();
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

    // SDL_LoadFile opens with SDL_IOFromFile, which on Windows does not let the file be replaced, like a program that polls it
    TEST_F(FileReadWriteTest, AtomicWriteGetsThroughAReaderThatOpensTheTargetOverAndOver) {
        if constexpr (!Thread::kAvailable) {
            GTEST_SKIP() << "no threads in this build";
        }
        constexpr int kWrites = 300;
        const String first(kScratchBound, 'a');
        const String second(2 * kScratchBound, 'b');
        const String path = _folder.Write("target.txt", first);

        std::atomic<bool> stop{false};
        std::atomic<int> reads{0};
        std::atomic<int> mixed{0};
        Thread reader("FileReadWriteTestReader", [&] {
            while (!stop.load()) {
                size_t size = 0;
                if (void* data = SDL_LoadFile(path.c_str(), &size)) {
                    const StringView content(static_cast<const char*>(data), size);
                    mixed += content == StringView(first) || content == StringView(second) ? 0 : 1;
                    ++reads;
                    SDL_free(data);
                }
                SDL_Delay(1);
            }
        });
        const bool readerRuns = WaitUntil([&] { return reads.load() > 0; });
        String failure;
        for (int write = 0; write < kWrites && failure.empty(); ++write) {
            const String& next = write % 2 == 0 ? second : first;
            if (const auto written = WriteFileAtomically(path, StringView{next}, WriteDurability::Flushed); !written) {
                failure = written.error();
            }
        }
        stop = true;
        reader.join();

        ASSERT_TRUE(readerRuns);
        EXPECT_TRUE(failure.empty()) << failure;
        EXPECT_EQ(mixed.load(), 0) << "a read saw neither the old nor the new content";
        EXPECT_FALSE(Exists(Format("{}{}", path, kAtomicTempSuffix)));
    }

#ifdef _WIN32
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

    // The temp name leads into a pipe, which takes the bytes and cannot be synced: only a write that syncs before its rename fails here
    TEST_F(FileReadWriteTest, AtomicWriteSyncsTheTempFileBeforeTheRename) {
        ScopedPipe pipe;
        ASSERT_TRUE(pipe.IsOpen());
        const String path = _folder.PathOf("durable.txt");
        const String temp = Format("{}{}", path, kAtomicTempSuffix);
        CreateSymlink(Path(temp), Path(pipe.WritePath()));
        ASSERT_TRUE(IsSymbolicLink(temp));

        const uint64_t before = FileSyncCount();
        const auto written = WriteFileAtomically(path, StringView{"new"});

        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find("Cannot sync"), String::npos) << written.error();
        EXPECT_EQ(FileSyncCount() - before, 1u) << "a failed sync is counted too";
        EXPECT_FALSE(Exists(path));
        EXPECT_FALSE(IsSymbolicLink(temp));
    }

    // The pipe refuses a disk sync, so this fails on any sync of the temp file, also one that goes past File::Sync and its counter
    TEST_F(FileReadWriteTest, FlushedAtomicWriteMakesNoDiskSync) {
        ScopedPipe pipe;
        ASSERT_TRUE(pipe.IsOpen());
        const String path = _folder.PathOf("flushed.txt");
        const String temp = Format("{}{}", path, kAtomicTempSuffix);
        CreateSymlink(Path(temp), Path(pipe.WritePath()));
        ASSERT_TRUE(IsSymbolicLink(temp));

        const auto written = WriteFileAtomically(path, StringView{"new"}, WriteDurability::Flushed);

        ASSERT_TRUE(written.has_value()) << written.error();
        EXPECT_EQ(pipe.ReadAvailable(), "new");
        EXPECT_TRUE(IsSymbolicLink(path)) << "the temp name was renamed over the target";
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
