#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectHistory.h>
#include <BECore/FileSystem/SentProject.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    namespace {

        using Paths = Vector<String>;

        static_assert(std::is_copy_constructible_v<ProjectHistory> && std::is_copy_assignable_v<ProjectHistory>);

        class ProjectHistoryTest : public ::testing::Test {
        protected:
            ProjectHistoryTest() {
                Write("project.xml", R"(<project name="K" startScene="main"/>)");
                Write("assets/a.txt", "one");
            }

            void Write(StringView path, StringView text) const {
                WriteFile(_project / path, text);
            }

            void Remove(StringView path) const {
                EXPECT_TRUE(RemoveFile((_project / path).View()).has_value()) << path.data();
            }

            Optional<uint64_t> Capture(ProjectHistory& history, StringView author = {}) const {
                const auto made = history.Capture(author, "test");
                EXPECT_TRUE(made.has_value()) << (made ? "" : made.error().c_str());
                return made ? *made : std::nullopt;
            }

            static Vector<ProjectPoint> Points(const ProjectHistory& history) {
                auto points = history.Points();
                EXPECT_TRUE(points.has_value()) << (points ? "" : points.error().c_str());
                return points ? std::move(*points) : Vector<ProjectPoint>();
            }

            static Vector<uint64_t> Numbers(const ProjectHistory& history) {
                Vector<uint64_t> numbers;
                for (const ProjectPoint& point : Points(history)) {
                    numbers.push_back(point.number);
                }
                return numbers;
            }

            /// The names of the copies in the store
            Paths Objects() const {
                Paths names;
                const auto walked = WalkDirectory((_store / "objects").View(), WalkMode::Folder, [&names](StringView name, FileKind) {
                    names.emplace_back(name);
                    return true;
                });
                EXPECT_TRUE(walked.has_value());
                return names;
            }

            /// Overwrites the copy that holds @p text with as many other bytes
            Path DamageCopyOf(StringView text) const {
                for (const String& name : Objects()) {
                    const Path object = _store / "objects" / name;
                    if (ReadFile(object) == text) {
                        WriteFile(object, String(text.size(), '?'));
                        return object;
                    }
                }
                ADD_FAILURE() << "no copy holds " << text.data();
                return {};
            }

            Path RecordOf(uint64_t number) const {
                return _store / "points" / "{:08}.json"_format(number);
            }

            TestTempFolder _root{"ProjectHistory"};
            Path _project = _root.Root() / "project";
            Path _store = _project / ".bagi-backup" / "history";
        };

        TEST_F(ProjectHistoryTest, TheFirstPointHoldsTheProjectAndNamesNoChange) {
            Write(".env", "secret");
            ProjectHistory history(_project);
            EXPECT_EQ(Capture(history), Optional<uint64_t>(1));

            const Vector<ProjectPoint> points = Points(history);
            ASSERT_EQ(points.size(), 1u);
            EXPECT_EQ(points[0].label, "test");
            EXPECT_EQ(points[0].added, Paths());
            EXPECT_EQ(Objects().size(), 2u) << "one per file a send takes";
            EXPECT_EQ(ReadFile(_store / ".gitignore"), "*\n");
        }

        TEST_F(ProjectHistoryTest, ACopyOfAUsedHistoryCapturesAndListsItsPoints) {
            ProjectHistory history(_project);
            Capture(history);

            ProjectHistory copy(history);
            Write("assets/a.txt", "two!");
            EXPECT_EQ(Capture(copy), Optional<uint64_t>(2));
            EXPECT_EQ(Numbers(copy), (Vector<uint64_t>{2, 1}));

            ProjectHistory assigned(_root.Root() / "other");
            assigned = copy;
            Write("assets/a.txt", "three");
            EXPECT_EQ(Capture(assigned), Optional<uint64_t>(3));
            EXPECT_EQ(Numbers(assigned), (Vector<uint64_t>{3, 2, 1}));
            EXPECT_EQ(Numbers(history), (Vector<uint64_t>{3, 2, 1}));
        }

        TEST_F(ProjectHistoryTest, APointSaysWhatItAddedChangedAndRemoved) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "two!");
            Write("assets/b.txt", "new");
            Remove("project.xml");
            ASSERT_EQ(Capture(history, "Claude"), Optional<uint64_t>(2));

            const auto point = history.Point(2);
            ASSERT_TRUE(point.has_value()) << point.error().c_str();
            EXPECT_EQ(point->author, "Claude");
            EXPECT_EQ(point->added, Paths{"assets/b.txt"});
            EXPECT_EQ(point->changed, Paths{"assets/a.txt"});
            EXPECT_EQ(point->removed, Paths{"project.xml"});
            EXPECT_EQ(Numbers(history), (Vector<uint64_t>{2, 1}));
        }

        TEST_F(ProjectHistoryTest, NothingNewMakesNoPointAndReadsNoUnchangedFile) {
            ProjectHistory history(_project);
            Capture(history);
            EXPECT_EQ(Capture(history), std::nullopt);

            // Other bytes under the size and write time the point has: only a reading would tell them apart
            const Path kept = _root.Root() / "time";
            WriteFile(kept, "");
            CopyWriteTime(_project / "assets/a.txt", kept);
            Write("assets/a.txt", "eno");
            CopyWriteTime(kept, _project / "assets/a.txt");

            EXPECT_EQ(Capture(history), std::nullopt);
            EXPECT_EQ(Numbers(history), Vector<uint64_t>{1});
            EXPECT_EQ(Objects().size(), 2u);
        }

        TEST_F(ProjectHistoryTest, EqualContentIsCopiedOnce) {
            Write("assets/same.txt", "one");
            ProjectHistory history(_project);
            Capture(history);
            EXPECT_EQ(Objects().size(), 2u);
        }

        TEST_F(ProjectHistoryTest, ALostCopyIsMadeAgainByTheNextCapture) {
            ProjectHistory history(_project);
            Capture(history);
            const Paths objects = Objects();
            for (const String& name : objects) {
                ASSERT_TRUE(RemoveFile((_store / "objects" / name).View()).has_value());
            }
            EXPECT_FALSE(history.Point(1).has_value());

            EXPECT_EQ(Capture(history), std::nullopt);
            EXPECT_TRUE(history.Point(1).has_value());
        }

        TEST_F(ProjectHistoryTest, TheOldestPointsAndWhatOnlyTheyNamedGoPastTheCount) {
            ProjectHistory history(_project, {.maxPoints = 3});
            Capture(history);
            for (const StringView text : {"2", "33", "444", "5555"}) {
                Write("assets/a.txt", text);
                Capture(history);
            }
            EXPECT_EQ(Numbers(history), (Vector<uint64_t>{5, 4, 3}));
            EXPECT_EQ(Objects().size(), 4u) << "three states of a.txt and project.xml";
        }

        TEST_F(ProjectHistoryTest, PastTheBytesTheTwoNewestPointsStay) {
            ProjectHistory history(_project, {.maxStoreBytes = 1});
            Capture(history);
            Write("assets/a.txt", "22");
            Capture(history);
            Write("assets/a.txt", "333");
            Capture(history);
            EXPECT_EQ(Numbers(history), (Vector<uint64_t>{3, 2}));
            EXPECT_TRUE(history.Point(2).has_value());
        }

        TEST_F(ProjectHistoryTest, AFileOverTheLimitIsListedAndNotCopied) {
            const String large(100, 'x');
            Write("assets/large.bin", large);
            ProjectHistory history(_project, {.maxFileBytes = 64});
            Capture(history);
            EXPECT_EQ(Capture(history), std::nullopt);

            const auto point = history.Point(1);
            ASSERT_TRUE(point.has_value()) << point.error().c_str();
            EXPECT_EQ(point->notKept, Paths{"assets/large.bin"});
            EXPECT_EQ(Objects().size(), 2u);
        }

        TEST_F(ProjectHistoryTest, ARecordThatDoesNotReadIsRefusedAndTheHistoryGoesOn) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "two!");
            Capture(history);
            WriteFile(RecordOf(2), "{");

            const auto point = history.Point(2);
            ASSERT_FALSE(point.has_value());
            EXPECT_NE(point.error().find("Restore point 2"), String::npos) << point.error().c_str();
            EXPECT_EQ(Numbers(history), Vector<uint64_t>{1});
            EXPECT_EQ(Capture(history), Optional<uint64_t>(3));
        }

        TEST_F(ProjectHistoryTest, ARecordThatNamesAPathOutsideTheProjectFilesIsRefused) {
            ProjectHistory history(_project);
            Capture(history);
            const String record = ReadFile(RecordOf(1));
            const size_t at = record.find("assets/a.txt");
            ASSERT_NE(at, String::npos);
            for (const StringView path : {"../outside.txt", "assets/../../outside.txt", "/etc/hosts", ".git/config", ".bagi-backup/builds.json", ".env"}) {
                String forged = record;
                forged.replace(at, StringView("assets/a.txt").size(), path.data(), path.size());
                WriteFile(RecordOf(1), forged);
                EXPECT_FALSE(history.Point(1).has_value()) << path.data();
            }
        }

        ProjectRestore Restore(ProjectHistory& history, uint64_t number, const Paths& paths = {}, StringView author = {}) {
            auto restored = history.Restore(number, paths, author, "restore");
            EXPECT_TRUE(restored.has_value()) << (restored ? "" : restored.error().c_str());
            return restored ? std::move(*restored) : ProjectRestore();
        }

        TEST_F(ProjectHistoryTest, ARestoreRewritesRemakesAndRemoves) {
            Write("assets/b.txt", "kept");
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "changed");
            Remove("assets/b.txt");
            Write("assets/new/c.txt", "made since");
            Capture(history, "Claude");

            const ProjectRestore restored = Restore(history, 1);
            EXPECT_EQ(restored.written, (Paths{"assets/a.txt", "assets/b.txt"}));
            EXPECT_EQ(restored.removed, Paths{"assets/new/c.txt"});
            EXPECT_EQ(restored.before, 2u);
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "one");
            EXPECT_EQ(ReadFile(_project / "assets/b.txt"), "kept");
            EXPECT_FALSE(PathExists(_project / "assets/new/c.txt"));
        }

        TEST_F(ProjectHistoryTest, ARestoreCanItselfBeRestored) {
            ProjectHistory history(_project);
            Capture(history);
            // Not captured: the restore has to keep it before it writes
            Write("assets/a.txt", "not yet in a point");

            const ProjectRestore restored = Restore(history, 1);
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "one");
            Restore(history, restored.before);
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "not yet in a point");
        }

        TEST_F(ProjectHistoryTest, ARestoreReadsAFileItsSizeAndTimeHide) {
            ProjectHistory history(_project);
            Capture(history);
            const Path kept = _root.Root() / "time";
            WriteFile(kept, "");
            CopyWriteTime(_project / "assets/a.txt", kept);
            Write("assets/a.txt", "eno");
            CopyWriteTime(kept, _project / "assets/a.txt");

            const ProjectRestore restored = Restore(history, 1);
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "one");
            Restore(history, restored.before);
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "eno");
        }

        TEST_F(ProjectHistoryTest, ARestoreOfNamedFilesLeavesTheOthers) {
            Write("assets/b.txt", "b");
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "a2");
            Write("assets/b.txt", "b2");

            EXPECT_EQ(Restore(history, 1, {"assets/a.txt"}).written, Paths{"assets/a.txt"});
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "one");
            EXPECT_EQ(ReadFile(_project / "assets/b.txt"), "b2");
            EXPECT_FALSE(history.Restore(1, Paths{"assets/none.txt"}, {}, "restore").has_value());
        }

        TEST_F(ProjectHistoryTest, AFolderAndAFileMaySwapTheirNames) {
            Write("assets/x", "a file");
            ProjectHistory history(_project);
            Capture(history);
            Remove("assets/x");
            Write("assets/x/y.txt", "below a folder");

            const ProjectRestore restored = Restore(history, 1);
            EXPECT_EQ(ReadFile(_project / "assets/x"), "a file");
            Restore(history, restored.before);
            EXPECT_EQ(ReadFile(_project / "assets/x/y.txt"), "below a folder");
        }

        TEST_F(ProjectHistoryTest, ANameChangedInItsCaseAloneDoesNotLoseTheFile) {
            ProjectHistory history(_project);
            Capture(history);
            ASSERT_TRUE(RenameFile((_project / "assets/a.txt").View(), (_project / "assets/A.txt").View()).has_value());

            Restore(history, 1);
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "one");
        }

        TEST_F(ProjectHistoryTest, AMissingOrDamagedCopyWritesNothing) {
            Write("assets/b.txt", "b");
            ProjectHistory history(_project);
            Capture(history);
            const Paths first = Objects();
            Write("assets/a.txt", "a2");
            Write("assets/b.txt", "b2");
            Write("assets/c.txt", "c");
            Capture(history);
            // The copy of the old b.txt, told by its size
            for (const String& name : first) {
                const Path object = _store / "objects" / name;
                if (ReadFile(object) == "b") {
                    WriteFile(object, "?");
                }
            }

            EXPECT_FALSE(history.Restore(1, {}, {}, "restore").has_value());
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "a2");
            EXPECT_TRUE(PathExists(_project / "assets/c.txt"));
        }

        TEST_F(ProjectHistoryTest, ARestoreGoesThroughNoLinkAndOutOfNoFolder) {
            const Path outside = _root.Root() / "outside";
            WriteFile(outside / "shared.txt", "outside");
            ProjectHistory history(_project);
            Capture(history);
            CreateSymlink(_project / "assets" / "linked", outside);
            Write("assets/a.txt", "a2");
            Capture(history);

            EXPECT_FALSE(history.Restore(1, {}, {}, "restore").has_value()) << "it would remove through the link";
            EXPECT_TRUE(PathExists(outside / "shared.txt"));
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "a2");
            EXPECT_FALSE(history.Restore(1, Paths{"../outside/shared.txt"}, {}, "restore").has_value());

            RemoveDirectory(_project / "assets" / "linked");
            Remove("assets/a.txt");
            CreateSymlink(_project / "assets" / "a.txt", outside / "shared.txt");
            EXPECT_FALSE(history.Restore(1, {}, {}, "restore").has_value()) << "it would write through the link";
            EXPECT_EQ(ReadFile(outside / "shared.txt"), "outside");
        }

        TEST_F(ProjectHistoryTest, AFileTooLargeToCopyIsLeftAsItIs) {
            ProjectHistory history(_project, {.maxFileBytes = 64});
            Capture(history);
            const String large(100, 'x');
            Write("assets/a.txt", large);
            Write("assets/large.bin", large);

            const ProjectRestore restored = Restore(history, 1);
            EXPECT_EQ(restored.left, (Paths{"assets/a.txt", "assets/large.bin"}));
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), large);
            EXPECT_TRUE(PathExists(_project / "assets/large.bin"));
        }

        TEST_F(ProjectHistoryTest, TheMakerOfAContentIsKnownWhileItStays) {
            ProjectHistory history(_project);
            Capture(history);
            EXPECT_EQ(history.LastAuthorOf("assets/a.txt"), std::nullopt) << "it was there before any client";
            Write("assets/b.txt", "b");
            Capture(history, "Claude");
            EXPECT_EQ(history.LastAuthorOf("assets/b.txt"), Optional<String>("Claude"));

            ASSERT_TRUE(RenameFile((_project / "assets/b.txt").View(), (_project / "assets/moved.txt").View()).has_value());
            Capture(history);
            EXPECT_EQ(history.LastAuthorOf("assets/moved.txt"), Optional<String>("Claude"));

            Write("assets/moved.txt", "the person's");
            EXPECT_EQ(history.LastAuthorOf("assets/moved.txt"), std::nullopt) << "edited, in no point yet";
            Capture(history);
            EXPECT_EQ(history.LastAuthorOf("assets/moved.txt"), std::nullopt);
        }

        TEST_F(ProjectHistoryTest, ARestoredContentStaysItsMakers) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "agent's");
            Capture(history, "Claude");

            Restore(history, 1, {}, "Claude");
            EXPECT_EQ(history.LastAuthorOf("assets/a.txt"), std::nullopt) << "the person's file, though an agent brought it back";
            Restore(history, 2);
            EXPECT_EQ(history.LastAuthorOf("assets/a.txt"), Optional<String>("Claude"));
            EXPECT_EQ(Points(history).front().changed, Paths{"assets/a.txt"});
        }

        TEST_F(ProjectHistoryTest, TheStoreIsNotPartOfWhatASendTakes) {
            const auto before = HashProjectFiles(_project);
            ProjectHistory history(_project);
            Capture(history);
            const auto after = HashProjectFiles(_project);
            ASSERT_TRUE(before.has_value() && after.has_value());
            EXPECT_EQ(after->fingerprint, before->fingerprint);
            EXPECT_EQ(after->stamp, before->stamp);
        }

        TEST_F(ProjectHistoryTest, ARestoreRepairsTheCopiesOfWhatItOverwrites) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "two");
            Capture(history);
            // The size the record has, other bytes: what a copy torn by a power loss may hold
            DamageCopyOf("two");

            const ProjectRestore restored = Restore(history, 1);
            const auto back = history.Restore(restored.before, {}, {}, "restore");
            ASSERT_TRUE(back.has_value()) << back.error().c_str();
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "two");
        }

        TEST_F(ProjectHistoryTest, ADamagedCopyIsNoWayBack) {
            ProjectHistory history(_project);
            Capture(history);
            ASSERT_TRUE(history.FindCopy("assets/a.txt").has_value());
            DamageCopyOf("one");
            EXPECT_FALSE(history.FindCopy("assets/a.txt").has_value());
        }

        TEST_F(ProjectHistoryTest, ADamagedCopyIsMadeAgainWhenItsContentIsStoredAgain) {
            ProjectHistory history(_project);
            Capture(history);
            const Path copy = DamageCopyOf("one");
            Write("assets/a.txt", "two!");
            Capture(history);
            Write("assets/a.txt", "one");
            Capture(history);
            EXPECT_EQ(ReadFile(copy), "one");
        }

        TEST_F(ProjectHistoryTest, APointPastTheLimitReadsOnlyTheRecordsItHasNotSeen) {
            ProjectHistory history(_project, {.maxPoints = 5});
            String text;
            for (uint32_t state = 0; state < 9; ++state) {
                Write("assets/a.txt", text += 'x');
                const uint64_t before = history.RecordsRead();
                ASSERT_TRUE(Capture(history).has_value());
                const uint64_t captured = history.RecordsRead();
                const size_t points = Points(history).size();
                if (state < 5) {
                    continue;
                }
                EXPECT_LE(captured - before, 2u) << "the newest point and the one just made";
                EXPECT_EQ(history.RecordsRead(), captured) << "the list needs no record read again";
                EXPECT_EQ(points, 5u);
            }
        }

        TEST_F(ProjectHistoryTest, AStoreThatWasFullAtTheStartIsReadOnce) {
            String text;
            {
                ProjectHistory history(_project, {.maxPoints = 5});
                for (uint32_t state = 0; state < 5; ++state) {
                    Write("assets/a.txt", text += 'x');
                    Capture(history);
                }
            }
            ProjectHistory reopened(_project, {.maxPoints = 5});
            ASSERT_EQ(Capture(reopened), std::nullopt);
            for (uint32_t state = 0; state < 2; ++state) {
                Write("assets/a.txt", text += 'x');
                const uint64_t before = reopened.RecordsRead();
                ASSERT_TRUE(Capture(reopened).has_value());
                EXPECT_LE(reopened.RecordsRead() - before, 2u);
            }
        }

        TEST_F(ProjectHistoryTest, WhatAnotherEditorAddedIsKeptByAPrune) {
            ProjectHistory mine(_project, {.maxPoints = 4});
            Capture(mine);
            ProjectHistory other(_project);
            for (const StringView text : {"22", "333", "4444"}) {
                Write("assets/a.txt", text);
                Capture(other);
            }
            Write("assets/a.txt", "55555");
            Capture(mine);

            ASSERT_EQ(Numbers(mine), (Vector<uint64_t>{5, 4, 3, 2}));
            for (const uint64_t number : Numbers(mine)) {
                EXPECT_TRUE(mine.Point(number).has_value()) << number;
            }
        }

        TEST_F(ProjectHistoryTest, ARecordChangedSinceItWasReadStopsTheRemovalOfContents) {
            ProjectHistory history(_project, {.maxPoints = 3});
            Capture(history);
            Write("assets/a.txt", "22");
            Capture(history);
            Write("assets/a.txt", "333");
            Capture(history);
            // Another editor's record in its place, in a format this one cannot read, naming a content of its own
            WriteFile(_store / "objects" / String(64, 'a'), "named by a newer record");
            WriteFile(RecordOf(3), "{");
            const Paths before = Objects();

            Write("assets/a.txt", "4444");
            Capture(history);

            ASSERT_FALSE(PathExists(RecordOf(1))) << "the count was not passed";
            const Paths after = Objects();
            for (const String& name : before) {
                EXPECT_NE(std::find(after.begin(), after.end(), name), after.end()) << name.c_str();
            }
        }

        TEST_F(ProjectHistoryTest, PastTheBytesAKeptRecordThatDoesNotReadKeepsEveryContent) {
            ProjectHistory history(_project, {.maxStoreBytes = 500});
            Capture(history);
            Write("assets/a.txt", String(1000, 'y'));
            Capture(history);
            WriteFile(RecordOf(2), "{");
            Write("assets/a.txt", "333");
            Capture(history);
            const Paths before = Objects();
            ASSERT_EQ(before.size(), 4u) << "what only the damaged record names is there";

            Write("assets/a.txt", "4444");
            const uint64_t read = history.RecordsRead();
            Capture(history);

            EXPECT_LE(history.RecordsRead() - read, 2u) << "the damaged record is not read again";
            const Paths after = Objects();
            for (const String& name : before) {
                EXPECT_NE(std::find(after.begin(), after.end(), name), after.end()) << name.c_str();
            }
        }

        TEST_F(ProjectHistoryTest, AFileThatCannotBeReadIsLeftOutOfThePointAndNamed) {
            Write("assets/b.txt", "b");
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "held by another program");
            Write("assets/b.txt", "b2!");
            const LockedFile lock(_project / "assets/a.txt");
            if (!lock.IsLocked()) {
                GTEST_SKIP() << kCannotLockMessage;
            }

            ASSERT_EQ(Capture(history), Optional<uint64_t>(2));
            const auto point = history.Point(2);
            ASSERT_TRUE(point.has_value()) << point.error().c_str();
            EXPECT_EQ(point->leftOut, Paths{"assets/a.txt"});
            EXPECT_EQ(point->changed, Paths{"assets/b.txt"});
            EXPECT_EQ(point->removed, Paths());
            EXPECT_EQ(Capture(history), std::nullopt);
            EXPECT_EQ(history.LeftOut(), Paths{"assets/a.txt"});
        }

        TEST_F(ProjectHistoryTest, AStoreThatCannotBeWrittenFailsThePointAndLeavesNothingOut) {
            ProjectHistory history(_project);
            Capture(history);
            // Where a new content is copied to
            MakeDirectory(_store / "objects" / "incoming.tmp");
            Write("assets/a.txt", "two!");

            EXPECT_FALSE(history.Capture({}, "test").has_value());
            EXPECT_EQ(history.LeftOut(), Paths());
            EXPECT_EQ(Numbers(history), Vector<uint64_t>{1});
        }

        TEST_F(ProjectHistoryTest, AProjectThatBringsALinkInTheStoreHasNothingWrittenThroughIt) {
            const Path outside = _root.Root() / "outside.txt";
            WriteFile(outside, "kept");
            MakeDirectory(_store / "objects");
            // Where a new content is copied to
            CreateSymlink(_store / "objects" / "incoming.tmp", outside);
            ProjectHistory history(_project);

            EXPECT_EQ(Capture(history), Optional<uint64_t>(1));

            EXPECT_EQ(ReadFile(outside), "kept");
        }

        TEST_F(ProjectHistoryTest, ARestoreNeitherRemovesNorRewritesWhatAPointLeftOut) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "held by another program");
            {
                const LockedFile lock(_project / "assets/a.txt");
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                ASSERT_EQ(Capture(history), Optional<uint64_t>(2));
                // The point that holds it and the one that does not
                for (const uint64_t number : {uint64_t{1}, uint64_t{2}}) {
                    const ProjectRestore restored = Restore(history, number);
                    EXPECT_EQ(restored.left, Paths{"assets/a.txt"}) << number;
                    EXPECT_EQ(restored.written, Paths()) << number;
                    EXPECT_EQ(restored.removed, Paths()) << number;
                }
            }
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "held by another program");

            const ProjectRestore restored = Restore(history, 2);
            EXPECT_EQ(restored.left, Paths{"assets/a.txt"});
            EXPECT_EQ(restored.removed, Paths());
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "held by another program");
        }

        TEST_F(ProjectHistoryTest, ARestoreLeavesWhatCannotBeReadNow) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "changed since");
            Write("assets/made.txt", "made since");
            Capture(history);
            {
                const LockedFile changed(_project / "assets/a.txt");
                const LockedFile made(_project / "assets/made.txt");
                if (!changed.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                const ProjectRestore restored = Restore(history, 1);
                EXPECT_EQ(restored.left, (Paths{"assets/a.txt", "assets/made.txt"}));
                EXPECT_EQ(restored.written, Paths());
                EXPECT_EQ(restored.removed, Paths());
                EXPECT_EQ(Restore(history, 1, {"assets/made.txt"}).left, Paths{"assets/made.txt"});
            }
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "changed since");
            EXPECT_EQ(ReadFile(_project / "assets/made.txt"), "made since");
        }

        TEST_F(ProjectHistoryTest, ALinkThatLeadsNowhereDoesNotStopThePoint) {
            Write("assets/gone.txt", "a file then");
            ProjectHistory history(_project);
            Capture(history);
            Remove("assets/gone.txt");
            CreateSymlink(_project / "assets/gone.txt", _root.Root() / "nowhere");

            ASSERT_TRUE(Capture(history).has_value());
            EXPECT_EQ(history.LeftOut(), Paths{"assets/gone.txt"});
            EXPECT_FALSE(HashProjectFiles(_project).has_value()) << "a send takes every file or none";
            EXPECT_EQ(Restore(history, 1).left, Paths{"assets/gone.txt"});
            EXPECT_TRUE(IsSymbolicLink((_project / "assets/gone.txt").View()));
        }

        TEST_F(ProjectHistoryTest, WhatIsBelowAFolderThatCannotBeListedIsNotRemoved) {
            const Path outside = _root.Root() / "outside";
            WriteFile(outside / "shared.txt", "shared");
            CreateSymlink(_project / "assets/linked", outside);
            ProjectHistory history(_project);
            Capture(history);
            RemoveDirectory(outside);

            ASSERT_TRUE(Capture(history).has_value());
            const auto point = history.Point(2);
            ASSERT_TRUE(point.has_value()) << point.error().c_str();
            EXPECT_EQ(point->leftOut, Paths{"assets/linked"});
            EXPECT_EQ(point->removed, Paths());

            const ProjectRestore restored = Restore(history, 1);
            EXPECT_EQ(restored.left, (Paths{"assets/linked", "assets/linked/shared.txt"}));
            EXPECT_EQ(restored.written, Paths());
            EXPECT_TRUE(IsSymbolicLink((_project / "assets/linked").View()));
        }

        TEST_F(ProjectHistoryTest, AFileThatReadsAgainHasNoMaker) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "held by another program");
            {
                const LockedFile lock(_project / "assets/a.txt");
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                Capture(history);
            }
            ASSERT_TRUE(Capture(history, "Claude").has_value());
            EXPECT_EQ(history.LastAuthorOf("assets/a.txt"), std::nullopt) << "it must not be replaced without asking";
        }

        TEST_F(ProjectHistoryTest, ARestoreIsRefusedWhereTheTempFileOfAWriteCannotBeRead) {
            ProjectHistory history(_project);
            Capture(history);
            Write("assets/a.txt", "changed since");
            Write("assets/a.txt.tmp", "another program's");
            const LockedFile lock(_project / "assets/a.txt.tmp");
            if (!lock.IsLocked()) {
                GTEST_SKIP() << kCannotLockMessage;
            }

            const auto restored = history.Restore(1, Paths{"assets/a.txt"}, {}, "restore");
            ASSERT_FALSE(restored.has_value());
            EXPECT_NE(restored.error().find("Nothing was restored"), String::npos) << restored.error().c_str();
            EXPECT_EQ(ReadFile(_project / "assets/a.txt"), "changed since");
        }

        TEST_F(ProjectHistoryTest, ARestoreRemovesNoFolderWithOneItCannotList) {
            Write("assets/x", "a file");
            ProjectHistory history(_project);
            Capture(history);
            Remove("assets/x");
            Write("assets/x/held/y.txt", "below a folder");
            LockedFile lock(_project / "assets/x/held");
            if (!lock.IsLocked()) {
                GTEST_SKIP() << kCannotLockMessage;
            }

            const auto restored = history.Restore(1, {}, {}, "restore");
            ASSERT_FALSE(restored.has_value());
            EXPECT_NE(restored.error().find("Nothing was restored"), String::npos) << restored.error().c_str();
            lock.Unlock();
            EXPECT_EQ(ReadFile(_project / "assets/x/held/y.txt"), "below a folder");
        }

    }  // namespace

}  // namespace BECore::Tests
