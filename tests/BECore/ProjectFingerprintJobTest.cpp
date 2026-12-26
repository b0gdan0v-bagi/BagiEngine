#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/Projects/ProjectFingerprintJob.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ProjectFingerprintJobTest : public ::testing::Test {
        protected:
            ProjectFingerprintJobTest() {
                WriteFile(_project / "project.xml", R"(<project name="K" startScene="main"/>)");
            }

            ProjectFingerprint Read(const String& stamp) const {
                ProjectFingerprintJob job(FingerprintThread::Caller);
                job.Start({{_project, stamp}});
                Optional<Vector<ProjectFingerprint>> read = job.Poll();
                EXPECT_TRUE(read && read->size() == 1u);
                return read && !read->empty() ? read->front() : ProjectFingerprint{};
            }

            TestTempFolder _root{"ProjectFingerprintJob"};
            Path _project = _root.Root() / "project";
        };

        TEST_F(ProjectFingerprintJobTest, AFolderWithTheRecordedStampIsNotReadAgain) {
            const ProjectFingerprint first = Read({});
            EXPECT_FALSE(first.unchanged);
            EXPECT_FALSE(first.files.fingerprint.empty());

            const ProjectFingerprint same = Read(first.files.stamp);
            EXPECT_TRUE(same.unchanged);
            EXPECT_TRUE(same.files.fingerprint.empty());

            WriteFile(_project / "assets" / "a.txt", "new");
            const ProjectFingerprint changed = Read(first.files.stamp);
            EXPECT_FALSE(changed.unchanged);
            EXPECT_NE(changed.files.fingerprint, first.files.fingerprint);
        }

        TEST_F(ProjectFingerprintJobTest, AnAnswerComesFromTheThreadOnceForEveryFolderInOrder) {
            const Path missing = _root.Root() / "missing";
            ProjectFingerprintJob job;
            job.Start({{_project, {}}, {missing, {}}});
            Optional<Vector<ProjectFingerprint>> read;
            ASSERT_TRUE(WaitUntil([&] { return (read = job.Poll()).has_value(); }));

            ASSERT_EQ(read->size(), 2u);
            EXPECT_EQ((*read)[0].folder, _project);
            EXPECT_TRUE((*read)[0].error.empty()) << (*read)[0].error.c_str();
            EXPECT_EQ((*read)[1].folder, missing);
            EXPECT_FALSE((*read)[1].error.empty());
            EXPECT_FALSE(job.IsRunning());
            EXPECT_FALSE(job.Poll());
        }

        TEST_F(ProjectFingerprintJobTest, ACancelledRunAnswersNothing) {
            ProjectFingerprintJob job;
            job.Start({{_project, {}}});
            job.Cancel();
            EXPECT_FALSE(job.IsRunning());
            EXPECT_FALSE(job.Poll());
        }

    }  // namespace

}  // namespace BECore::Tests
