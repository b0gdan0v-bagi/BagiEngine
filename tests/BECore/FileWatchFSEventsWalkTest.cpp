#if defined(__APPLE__)

#include <BECore/FileSystem/IFileWatchBackend.h>
#include <BECore/FileSystem/PlatformFileWatchBackend.h>
#include <Common/NativeFileWatch.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <atomic>
#include <chrono>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        constexpr int kFolders = 10;
        constexpr int kFilesPerFolder = 20;
        /// A move fseventsd dropped starts no walk, so it is not waited on for the whole limit
        constexpr std::chrono::milliseconds kDroppedEventLimit{10000};
        constexpr const char* kNoWalk = "the platform delivered no event (fseventsd under a storm of events)";

        /// Keeps what the walk of a moved-in folder posts. Only a walk posts its files: the stream names the folder alone
        class FileSink : public IFileWatchSink {
        public:
            void Post(const Path& realPath) override {
                if (!realPath.View().ends_with(".xml")) {
                    return;
                }
                OnFile();
                LockGuard lock(_mutex);
                _files.push_back(realPath);
            }

            [[nodiscard]] size_t Count() const {
                LockGuard lock(_mutex);
                return _files.size();
            }

            [[nodiscard]] bool Has(const Path& path) const {
                LockGuard lock(_mutex);
                for (const Path& file : _files) {
                    if (file == path) {
                        return true;
                    }
                }
                return false;
            }

        protected:
            virtual void OnFile() {}

        private:
            mutable Mutex _mutex{BE_LOCK_SITE("Walk test file sink")};
            Vector<Path> _files;
        };

        /// Holds the walk at its first file until the gate is opened
        class GatedSink : public FileSink {
        public:
            std::atomic<bool> reached = false;
            std::atomic<bool> open = false;
            std::atomic<bool> openedInTime = false;

        private:
            void OnFile() override {
                if (!reached.exchange(true)) {
                    openedInTime = WaitUntil([this] { return open.load(); });
                }
            }
        };

        /// Slow at each file, so a walk is still running when a case cuts it off, and nearly all of its time is inside this call
        class SlowSink : public FileSink {
        public:
            std::atomic<bool> posting = false;

        private:
            void OnFile() override {
                posting = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                posting = false;
            }
        };

    }  // namespace

    /// What the FSEvents backend does while it walks a folder
    class FileWatchBackendFSEventsWalkTest : public ::testing::Test {
    protected:
        void SetUp() override {
            if (!NativeFileWatchRequested()) {
                GTEST_SKIP() << kNativeFileWatchSkip;
            }
            _folder.emplace("fwf");
            MakeDirectory(Watched());
            MakeDirectory(Other());
        }

        Path Watched() const {
            return _folder->Root().LexicallyNormal() / "watched";
        }

        Path Other() const {
            return _folder->Root().LexicallyNormal() / "other";
        }

        Path Moved() const {
            return Watched() / "incoming";
        }

        static Path FileOf(const Path& root, int folder, int file) {
            return root / Format("sub{}", folder) / Format("{}.xml", file);
        }

        /// A folder of many files, written outside the watched one and then moved into it
        void MoveInATree() {
            const Path outside = _folder->Root().LexicallyNormal() / "outside";
            for (int folder = 0; folder < kFolders; ++folder) {
                for (int file = 0; file < kFilesPerFolder; ++file) {
                    WriteFile(FileOf(outside, folder, file), "one");
                }
            }
            const auto renamed = RenameFile(outside, Moved());
            EXPECT_TRUE(renamed.has_value()) << renamed.error().c_str();
        }

        Optional<TestTempFolder> _folder;
    };

    TEST_F(FileWatchBackendFSEventsWalkTest, AnotherWatchIsAddedAndRemovedDuringAWalkWhichStillPostsEveryFile) {
        GatedSink sink;
        const IntrusivePtr<IFileWatchBackend> backend = MakeFSEventsFileWatchBackend();
        backend->SetSink(&sink);
        backend->AddDirectory(Watched(), true);
        MoveInATree();

        const bool reached = WaitUntil([&sink] { return sink.reached.load(); }, kDroppedEventLimit);
        if (reached) {
            backend->AddDirectory(Other(), false);
            backend->RemoveDirectory(Other());
        }
        sink.open = true;
        const bool all = reached && WaitUntil([&sink] { return sink.Count() >= kFolders * kFilesPerFolder; });
        backend->Shutdown();

        if (!reached) {
            GTEST_SKIP() << kNoWalk;
        }
        EXPECT_TRUE(sink.openedInTime.load()) << "a change of the watches waited for the walk";
        EXPECT_TRUE(all);
        for (int folder = 0; folder < kFolders; ++folder) {
            for (int file = 0; file < kFilesPerFolder; ++file) {
                EXPECT_TRUE(sink.Has(FileOf(Moved(), folder, file))) << FileOf(Moved(), folder, file).CStr();
            }
        }
    }

    TEST_F(FileWatchBackendFSEventsWalkTest, ADirectoryRemovedDuringItsWalkPostsNothingAfterTheCallReturns) {
        SlowSink sink;
        const IntrusivePtr<IFileWatchBackend> backend = MakeFSEventsFileWatchBackend();
        backend->SetSink(&sink);
        backend->AddDirectory(Watched(), true);
        MoveInATree();

        const bool walking = WaitUntil([&sink] { return sink.Count() > 0; }, kDroppedEventLimit);
        backend->RemoveDirectory(Watched());
        const size_t posted = sink.Count();
        // Returns once the walk has ended, so whatever it was still to post is in by now
        backend->Shutdown();

        if (!walking) {
            GTEST_SKIP() << kNoWalk;
        }
        EXPECT_EQ(sink.Count(), posted);
    }

    TEST_F(FileWatchBackendFSEventsWalkTest, AShutdownDuringAWalkReturnsWithNoPostUnderWay) {
        SlowSink sink;
        const IntrusivePtr<IFileWatchBackend> backend = MakeFSEventsFileWatchBackend();
        backend->SetSink(&sink);
        backend->AddDirectory(Watched(), true);
        MoveInATree();

        const bool walking = WaitUntil([&sink] { return sink.Count() > 0; }, kDroppedEventLimit);
        backend->Shutdown();
        const bool posting = sink.posting.load();

        if (!walking) {
            GTEST_SKIP() << kNoWalk;
        }
        EXPECT_FALSE(posting) << "a walk was still running when Shutdown returned";
    }

}  // namespace BECore::Tests

#endif
