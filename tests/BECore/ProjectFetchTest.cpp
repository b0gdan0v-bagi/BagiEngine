#include <BECore/Config/ContentVersion.h>
#include <BECore/FakeBagiCiRunner.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/SentProject.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Projects/Builds/ProjectFetch.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFetched = R"({"ok":true,"folder":"x","build":{"id":7,"project":"K","sha256":"a","note":"","machine":"mac","madeAt":"t","size":1}})";

        BagiCiBuild Build(StringView project, int64_t id = 7) {
            BagiCiBuild build;
            build.id = id;
            build.project = String(project);
            build.sha256 = "a";
            build.machine = "mac";
            build.madeAt = "t";
            return build;
        }

        class ProjectFetchTest : public ::testing::Test {
        protected:
            ProjectFetchTest() {
                auto runner = MakeUnique<FakeBagiCiRunner>();
                _runner = runner.get();
                _fetch.emplace(std::move(runner), Library(), FingerprintThread::Caller);
            }

            ProjectLibrary Library() const {
                return ProjectLibrary(_root.Root() / "user", _bagi);
            }

            static void MakeProject(const Path& folder) {
                ASSERT_TRUE(CreateDirectories(folder.View()).has_value());
                WriteFile(folder / "project.xml", R"(<project name="K" startScene="main"/>)");
            }

            /// The folder the started `get` was told to make
            Path Target() const {
                const String& into = _runner->started.back()[2];
                return Path(StringView(into).substr(StringView("--into=").size()));
            }

            /// Starts @p build and ends the `get` with a project in its folder
            std::expected<Path, String> Download(const BagiCiBuild& build) {
                const auto started = _fetch->Start(String("bagi-ci"), build);
                EXPECT_TRUE(started.has_value() && !*started);
                MakeProject(Target());
                _runner->answer = BagiCiAnswer{0, String(kFetched), {}};
                const auto ended = _fetch->Poll();
                EXPECT_TRUE(ended.has_value());
                return ended ? *ended : std::unexpected(String("still running"));
            }

            TestTempFolder _root{"ProjectFetch"};
            Path _bagi = _root.Root() / "Bagi";
            FakeBagiCiRunner* _runner = nullptr;
            Optional<ProjectFetch> _fetch;
        };

        TEST_F(ProjectFetchTest, DownloadGoesToANewFolderAndItsVersionIsThenHere) {
            MakeProject(_bagi / "K");
            const auto folder = Download(Build("K"));
            ASSERT_TRUE(folder.has_value());
            EXPECT_EQ(*folder, _bagi / "K 2");

            const auto again = _fetch->Start(std::nullopt, Build("K"));
            ASSERT_TRUE(again.has_value());
            EXPECT_EQ(*again, Optional<Path>(*folder));
            EXPECT_EQ(_runner->started.size(), 1u);

            const Optional<ProjectBuildRecord> record = ReadProjectBuildRecord(*folder);
            const auto files = HashProjectFiles(*folder);
            ASSERT_TRUE(record && files);
            EXPECT_EQ(record->build, 7);
            EXPECT_EQ(record->project, "K");
            EXPECT_EQ(record->files, files->fingerprint);
            EXPECT_EQ(record->stamp, files->stamp);

            // Gone from the disk, it is downloaded again
            RemoveDirectory(*folder);
            const auto back = Download(Build("K"));
            ASSERT_TRUE(back.has_value());
            EXPECT_EQ(*back, _bagi / "K 2");
        }

        TEST_F(ProjectFetchTest, NewerContentAndNoProgramRunNothing) {
            BagiCiBuild newer = Build("K");
            newer.contentVersion = kContentVersion + 1;
            const auto refused = _fetch->Start(String("bagi-ci"), newer);
            ASSERT_FALSE(refused.has_value());
            EXPECT_NE(refused.error().find("update the editor"), String::npos);
            EXPECT_FALSE(_fetch->Start(std::nullopt, Build("K")).has_value());
            EXPECT_TRUE(_runner->started.empty());
        }

        TEST_F(ProjectFetchTest, NameOfAServerStaysInTheProjectsFolder) {
            for (const StringView name : {StringView("../../K"), StringView(".."), StringView("Коровани")}) {
                const auto folder = Download(Build(name, static_cast<int64_t>(_runner->started.size()) + 10));
                ASSERT_TRUE(folder.has_value());
                EXPECT_EQ(folder->Parent(), _bagi) << folder->View().data();
            }
            EXPECT_EQ(Target().Filename(), Path("Коровани"));
        }

        TEST_F(ProjectFetchTest, FailedOrCancelledDownloadRecordsNothing) {
            ASSERT_TRUE(_fetch->Start(String("bagi-ci"), Build("K")).has_value());
            EXPECT_FALSE(_fetch->Poll());
            _runner->answer = BagiCiAnswer{1, String(R"({"ok":false,"error":"no disk"})"), {}};
            const auto failed = _fetch->Poll();
            ASSERT_TRUE(failed.has_value());
            ASSERT_FALSE(failed->has_value());
            EXPECT_EQ(failed->error(), "no disk");

            ASSERT_TRUE(_fetch->Start(String("bagi-ci"), Build("K")).has_value());
            _fetch->Cancel();
            EXPECT_TRUE(_runner->cancelled);
            _runner->answer = BagiCiAnswer{-15, String(), {}};
            const auto cancelled = _fetch->Poll();
            ASSERT_TRUE(cancelled.has_value());
            EXPECT_FALSE(cancelled->has_value());
            EXPECT_FALSE(Library().FindBuild(7));
        }

        TEST_F(ProjectFetchTest, ACancelThatCameTooLateAnswersCancelledAndTheFolderKeepsItsRecord) {
            ASSERT_TRUE(_fetch->Start(String("bagi-ci"), Build("K")).has_value());
            const Path target = Target();
            MakeProject(target);
            _fetch->Cancel();
            _runner->answer = BagiCiAnswer{0, String(kFetched), {}};

            const auto ended = _fetch->Poll();

            ASSERT_TRUE(ended.has_value());
            EXPECT_FALSE(ended->has_value());
            EXPECT_EQ(Library().FindBuild(7), Optional<Path>(target));
        }

        TEST_F(ProjectFetchTest, OneBuildPerProjectTheOneSentLast) {
            const Vector<BagiCiBuild> latest = LatestBuilds({Build("a", 3), Build("b", 2), Build("a", 1)});
            ASSERT_EQ(latest.size(), 2u);
            EXPECT_EQ(latest[0].id, 3);
            EXPECT_EQ(latest[1].id, 2);
        }

    }  // namespace

}  // namespace BECore::Tests
