#include <BECore/FakeBagiCiRunner.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/Text/Utf8.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Projects/Builds/ProjectSend.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        BagiCiAnswer Put(StringView status, int64_t id = 7) {
            return {
                0, Format(R"({{"ok":true,"builds":[{{"path":"p","status":"{}","id":{},"project":"K","sha256":"a","note":"","machine":"mac","madeAt":"t","size":1}}],"page":null}})", status, id), {}};
        }

        class ProjectSendTest : public ::testing::Test {
        protected:
            ProjectSendTest() {
                auto runner = MakeUnique<FakeBagiCiRunner>();
                _runner = runner.get();
                _send.emplace(std::move(runner), ProjectLibrary(_root.Root() / "user", _root.Root() / "Bagi"), FingerprintThread::Caller);
                EXPECT_TRUE(CreateDirectories(_folder.View()).has_value());
                WriteFile(_folder / "project.xml", R"(<project name="K" startScene="main"/>)");
            }

            /// Starts a send and lets it reach the program
            void Begin(StringView note = "n") {
                const auto started = _send->Start(String("bagi-ci"), _folder, note);
                ASSERT_TRUE(started.has_value()) << started.error().c_str();
                EXPECT_FALSE(_send->Poll());
                ASSERT_TRUE(_runner->running);
            }

            std::expected<BagiCiSent, String> End(BagiCiAnswer answer) {
                _runner->answer = std::move(answer);
                const auto ended = _send->Poll();
                EXPECT_TRUE(ended.has_value());
                EXPECT_FALSE(_send->IsRunning());
                return ended ? *ended : std::unexpected(String("still running"));
            }

            String NoteOfTheLastPut() const {
                return String(StringView(_runner->started.back()[3]).substr(StringView("--note=").size()));
            }

            TestTempFolder _root{"ProjectSend"};
            Path _folder = _root.Root() / "Мои Коровани";
            FakeBagiCiRunner* _runner = nullptr;
            Optional<ProjectSend> _send;
        };

        TEST_F(ProjectSendTest, SentRecordsTheFilesOfBeforeThePackingAndTheNextSendNamesIt) {
            const auto before = HashProjectFiles(_folder);
            ASSERT_TRUE(before);
            ASSERT_NO_FATAL_FAILURE(Begin("first\ntry"));
            const Vector<String> expected{"bagi-ci", "put", Format("--project={}", _folder.View()), "--note=first try"};
            EXPECT_EQ(_runner->started.back(), expected);
            WriteFile(_folder / "late.txt", "written while it was sent");

            const auto sent = End(Put("sent"));
            ASSERT_TRUE(sent.has_value()) << sent.error().c_str();
            EXPECT_FALSE(sent->already);
            const Optional<ProjectBuildRecord> record = ReadProjectBuildRecord(_folder);
            ASSERT_TRUE(record);
            EXPECT_EQ(record->build, 7);
            EXPECT_EQ(record->project, "K");
            EXPECT_EQ(record->machine, "mac");
            EXPECT_EQ(record->files, before->fingerprint);
            EXPECT_EQ(record->stamp, before->stamp);

            ASSERT_NO_FATAL_FAILURE(Begin("second"));
            EXPECT_EQ(NoteOfTheLastPut(), "second (from #7)");
            const auto again = End(Put("already", 8));
            ASSERT_TRUE(again.has_value());
            EXPECT_TRUE(again->already);
            EXPECT_EQ(ReadProjectBuildRecord(_folder)->build, 8);
        }

        TEST_F(ProjectSendTest, FailureRecordsNothingAndSaysWhy) {
            const Pair<BagiCiAnswer, StringView> answers[] = {
                {{1, R"({"ok":false,"error":"1 failed","builds":[{"path":"p","status":"failed","error":"no space"}]})", {}}, "no space"},
                {{1, R"({"ok":false,"error":"stopped","builds":[]})", {}}, "stopped"},
                {{2, {}, "usage\nbagi-ci: no token\n"}, "no token"},
                {{0, R"({"ok":true,"builds":[]})", {}}, "nothing the editor can read"},
                {{0, R"({"ok":true,"builds":[{"path":"p","status":"sent"}]})", {}}, "nothing the editor can read"},
                {{0, R"({"ok":true,"builds":[{"path":"p","status":"maybe"}]})", {}}, "nothing the editor can read"},
            };
            for (const auto& [answer, reason] : answers) {
                ASSERT_NO_FATAL_FAILURE(Begin());
                const auto sent = End(answer);
                ASSERT_FALSE(sent.has_value()) << answer.report.c_str();
                EXPECT_NE(sent.error().find(String(reason)), String::npos) << sent.error().c_str();
                EXPECT_FALSE(ReadProjectBuildRecord(_folder));
            }
        }

        TEST_F(ProjectSendTest, CancelWhileTheFilesAreReadSendsNothing) {
            ASSERT_TRUE(_send->Start(String("bagi-ci"), _folder, "n").has_value());
            EXPECT_FALSE(_send->Start(String("bagi-ci"), _folder, "n").has_value());
            _send->Cancel();
            const auto ended = _send->Poll();
            ASSERT_TRUE(ended.has_value());
            EXPECT_FALSE(ended->has_value());
            EXPECT_TRUE(_runner->started.empty());
            EXPECT_FALSE(_send->IsRunning());
        }

        TEST_F(ProjectSendTest, CancelOfTheProgramIsACancelOnlyWhenNothingWasSent) {
            ASSERT_NO_FATAL_FAILURE(Begin());
            _send->Cancel();
            EXPECT_TRUE(_runner->cancelled);
            const auto stopped = End({1, R"({"ok":false,"error":"stopped","builds":[]})", {}});
            ASSERT_FALSE(stopped.has_value());
            EXPECT_NE(stopped.error().find("cancelled"), String::npos) << stopped.error().c_str();
            EXPECT_FALSE(ReadProjectBuildRecord(_folder));

            ASSERT_NO_FATAL_FAILURE(Begin());
            _send->Cancel();
            EXPECT_TRUE(End(Put("sent")).has_value());
            EXPECT_TRUE(ReadProjectBuildRecord(_folder));
        }

        TEST_F(ProjectSendTest, NoProgramAndNoProjectStartNothing) {
            EXPECT_FALSE(_send->Start(std::nullopt, _folder, "n").has_value());
            EXPECT_FALSE(_send->Start(String("bagi-ci"), _root.Root() / "nowhere", "n").has_value());
            EXPECT_FALSE(_send->IsRunning());
        }

        TEST_F(ProjectSendTest, LongNoteIsCutBetweenCharactersAndKeepsTheVersion) {
            String text;
            for (int i = 0; i < 400; ++i) {
                text += "ю";
            }
            const String note = BuildBagiCiNote(text, Optional<int64_t>(12));
            const String suffix = " (from #12)";
            EXPECT_EQ(Utf8::CountCodePoints(note), 300u);
            EXPECT_EQ(note, text.substr(0, (300 - suffix.size()) * StringView("ю").size()) + suffix);
            EXPECT_EQ(Utf8::CountCodePoints(BuildBagiCiNote(text, std::nullopt)), 300u);
            EXPECT_EQ(BuildBagiCiNote("\n", Optional<int64_t>(12)), "(from #12)");
        }

    }  // namespace

}  // namespace BECore::Tests
