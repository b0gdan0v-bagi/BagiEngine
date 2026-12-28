#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorFileLock.h>

namespace BECore::Tests {

    namespace {

        bool CanTake(const Path& file) {
            return EditorFileLock::Acquire(file, 0).has_value();
        }

    }  // namespace

    TEST(EditorFileLockTest, AHeldLockRefusesASecondHolderUntilItIsReleased) {
#ifdef PLATFORM_WEB
        GTEST_SKIP() << "the web build has one editor and locks nothing";
#endif
        const TestTempFolder folder("BagiEditorFileLockTest");
        const Path file = folder.Root() / "not-made-yet" / "a.lock";
        {
            const auto held = EditorFileLock::Acquire(file);
            ASSERT_TRUE(held.has_value()) << held.error().c_str();
            EXPECT_FALSE(CanTake(file));
            EXPECT_FALSE(EditorFileLock::Acquire(file, 20).has_value()) << "a wait ends too";
        }
        EXPECT_TRUE(CanTake(file));
    }

    TEST(EditorFileLockTest, ALockMovedAlongStaysHeldByItsNewOwner) {
#ifdef PLATFORM_WEB
        GTEST_SKIP() << "the web build has one editor and locks nothing";
#endif
        const TestTempFolder folder("BagiEditorFileLockTest");
        const Path file = folder.Root() / "a.lock";
        Optional<EditorFileLock> kept;
        {
            auto taken = EditorFileLock::Acquire(file);
            ASSERT_TRUE(taken.has_value()) << taken.error().c_str();
            kept.emplace(std::move(*taken));
        }
        EXPECT_FALSE(CanTake(file));
        kept.reset();
        EXPECT_TRUE(CanTake(file));
    }

    TEST(EditorFileLockTest, ALockFileLeftBehindBlocksNobody) {
        const TestTempFolder folder("BagiEditorFileLockTest");
        const Path file = folder.Root() / "a.lock";
        WriteFile(file, "left by an editor that crashed");
        EXPECT_TRUE(CanTake(file));
    }

    TEST(EditorFileLockTest, AFolderWithANameBeyondAsciiIsLockedToo) {
        const TestTempFolder folder("BagiEditorFileLockTest");
        const Path file = folder.Root() / "пользователь é" / "a.lock";
        const auto held = EditorFileLock::Acquire(file);
        ASSERT_TRUE(held.has_value()) << held.error().c_str();
        EXPECT_TRUE(IsRegularFile(file.View())) << "made under its own name";
#ifndef PLATFORM_WEB
        EXPECT_FALSE(CanTake(file));
#endif
    }

}  // namespace BECore::Tests
