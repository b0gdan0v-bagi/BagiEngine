#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectHistory.h>
#include <BECore/FileSystem/SentProject.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Paths = Vector<String>;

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

        TEST_F(ProjectHistoryTest, TheStoreIsNotPartOfWhatASendTakes) {
            const auto before = HashProjectFiles(_project);
            ProjectHistory history(_project);
            Capture(history);
            const auto after = HashProjectFiles(_project);
            ASSERT_TRUE(before.has_value() && after.has_value());
            EXPECT_EQ(after->fingerprint, before->fingerprint);
            EXPECT_EQ(after->stamp, before->stamp);
        }

    }  // namespace

}  // namespace BECore::Tests
