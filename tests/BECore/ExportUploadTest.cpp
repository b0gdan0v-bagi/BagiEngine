#include <Common/Printers.h>
#include <Widgets/Export/Upload/ExportSend.h>
#include <Widgets/Export/Upload/ExportUpload.h>
#include <Widgets/Projects/Builds/BagiCi.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// No case of this program may see the computer's own `bagi-ci`: what it sends would be sent
        class NoBagiCiEnvironment : public ::testing::Environment {
        public:
            void SetUp() override {
                SetBagiCiForTests(std::nullopt);
            }
        };

        [[maybe_unused]] const ::testing::Environment* const kNoBagiCi = ::testing::AddGlobalTestEnvironment(new NoBagiCiEnvironment());

    }  // namespace

    TEST(ExportUploadTest, OnePutTakesEveryFolderWithTheProjectsNameAndTheEnginesVersion) {
        const Vector<String> folders{"/my game/dist/mac", "/my game/dist/web"};
        const Vector<String> expected{"/bin/bagi-ci", "put", "--name=My Game", "--engine-version=1.2.3", "/my game/dist/mac", "/my game/dist/web"};
        EXPECT_EQ(BuildExportUploadLaunch("/bin/bagi-ci", "My Game", "1.2.3", {folders.data(), folders.size()}), expected);

        const Vector<String> bare{"/bin/bagi-ci", "put", "/my game/dist/mac", "/my game/dist/web"};
        EXPECT_EQ(BuildExportUploadLaunch("/bin/bagi-ci", {}, {}, {folders.data(), folders.size()}), bare);
    }

    TEST(ExportUploadTest, ANameThatStartsWithADashStaysTheValueOfItsFlag) {
        const Vector<String> folders{"/dist/web"};
        const Vector<String> expected{"/bin/bagi-ci", "put", "--name=-boss", "/dist/web"};
        EXPECT_EQ(BuildExportUploadLaunch("/bin/bagi-ci", "-boss", {}, {folders.data(), folders.size()}), expected);
    }

    TEST(ExportUploadTest, AReportTellsEachBuildAndThePage) {
        const auto report =
            ParseExportUploadReport(R"({"ok": true, "builds": [{"path": "/d/mac", "status": "sent", "size": 3}, {"path": "/d/web", "status": "already"}], "page": "https://example.invalid/builds"})");
        ASSERT_TRUE(report.has_value()) << report.error().c_str();
        EXPECT_TRUE(report->ok);
        EXPECT_EQ(report->page, "https://example.invalid/builds");
        ASSERT_EQ(report->builds.size(), 2u);
        EXPECT_EQ(report->builds[0].status, ExportUploadStatus::Sent);
        EXPECT_EQ(report->builds[1].status, ExportUploadStatus::Already);
    }

    TEST(ExportUploadTest, APartialAndAStoppedReportKeepTheirReasons) {
        const auto partial = ParseExportUploadReport(R"({"ok": false, "builds": [{"path": "/d/mac", "status": "sent"}, {"path": "/d/web", "status": "failed", "error": "too large"}], "page": null})");
        ASSERT_TRUE(partial.has_value()) << partial.error().c_str();
        EXPECT_FALSE(partial->ok);
        EXPECT_TRUE(partial->page.empty());
        ASSERT_EQ(partial->builds.size(), 2u);
        EXPECT_EQ(partial->builds[1].status, ExportUploadStatus::Failed);
        EXPECT_EQ(partial->builds[1].error, "too large");

        const auto stopped = ParseExportUploadReport(R"({"ok": false, "error": "stopped", "builds": [], "page": null})");
        ASSERT_TRUE(stopped.has_value()) << stopped.error().c_str();
        EXPECT_EQ(stopped->error, "stopped");
        EXPECT_TRUE(stopped->builds.empty());
    }

    TEST(ExportUploadTest, ATextOfAnotherShapeIsNoReport) {
        for (const StringView text :
             {StringView(), StringView("{"), StringView("[1]"), StringView(R"({"ok": true})"), StringView(R"({"builds": []})"), StringView(R"({"ok": "yes", "builds": []})"),
              StringView(R"({"ok": true, "builds": [1]})"), StringView(R"({"ok": true, "builds": [{"status": "lost"}]})"), StringView(R"({"ok": true, "builds": [], "page": 1})")}) {
            EXPECT_FALSE(ParseExportUploadReport(text).has_value()) << String(text).c_str();
        }
    }

    TEST(ExportUploadTest, AFolderTheReportDoesNotNameWasNotSentAndNoReportLeavesTheLastLineAsTheReason) {
        const ExportSendOutcome stopped = ReadExportSendOutcome(R"({"ok": false, "error": "stopped", "builds": [{"status": "sent"}], "page": null})", 2, 1, "[2/2] b 5%");
        ASSERT_EQ(stopped.builds.size(), 2u);
        EXPECT_EQ(stopped.builds[0].status, ExportUploadStatus::Sent);
        EXPECT_EQ(stopped.builds[1].status, ExportUploadStatus::Failed);
        EXPECT_EQ(stopped.builds[1].error, "stopped");
        EXPECT_EQ(stopped.error, "stopped");

        const ExportSendOutcome killed = ReadExportSendOutcome({}, 1, -9, "[1/1] a 5%");
        ASSERT_EQ(killed.builds.size(), 1u);
        EXPECT_EQ(killed.builds[0].status, ExportUploadStatus::Failed);
        EXPECT_NE(killed.error.find("-9"), String::npos) << "a line of progress is no reason";
    }

    TEST(ExportUploadTest, ProgressCountsTheFilesBeforeAndTheShareOfTheOneBeingSent) {
        EXPECT_EQ(ParseExportUploadProgress("[1/2] My Game.zip 50%"), Optional<float>(0.25f));
        EXPECT_EQ(ParseExportUploadProgress("[2/2] My Game.apk 100%"), Optional<float>(1.0f));
        EXPECT_EQ(ParseExportUploadProgress("[1/4] a 0%"), Optional<float>(0.0f));

        for (const StringView line : {StringView("bagi-ci: not set up"), StringView("[1/2] file"), StringView("[0/2] file 5%"), StringView("[3/2] file 5%"), StringView("[1/2] file 101%"),
                                      StringView("[1/2]%"), StringView("[x/2] file 5%")}) {
            EXPECT_FALSE(ParseExportUploadProgress(line).has_value()) << String(line).c_str();
        }
    }

}  // namespace BECore::Tests
