// The app document the editor opens by itself when it starts: the last one, else the product's.

#include <BECore/File/File.h>
#include <BECore/TestAppDocument.h>
#include <Common/EngineEnvironment.h>
#include <Common/LockedFile.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/StartDocument.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class StartDocumentTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _directory = TestTempDirectory("StartDocument");
                MakeEmptyDirectory(_directory);
                StartRun();
            }

            void TearDown() override {
                AppDocuments::DestroyInstance();
                RemoveDirectory(_directory);
            }

            /// The documents of a program that has just started
            void StartRun() {
                AppDocuments::DestroyInstance();
                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>("number"_intern);
                document->files[String("first")] = 1;
                document->files[String("second")] = 2;
                _document = document.Get();
                EXPECT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
            }

            [[nodiscard]] StartDocument MakeStart(StringView first = "number/first") const {
                return StartDocument(_directory, String(first));
            }

            Path _directory;
            TestAppDocument* _document = nullptr;
        };

    }  // namespace

    TEST_F(StartDocumentTest, AFirstStartOpensTheProductsAndALaterOneTheLast) {
        StartDocument first = MakeStart();
        first.Update();
        EXPECT_EQ(_document->GetDocumentName(), "first");

        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen("number/second").has_value());
        first.Update();

        StartRun();
        StartDocument second = MakeStart();
        second.Update();
        EXPECT_EQ(_document->GetDocumentName(), "second");
    }

    TEST_F(StartDocumentTest, AClosedDocumentStaysClosedInTheRunAndOpensAtTheNextStart) {
        StartDocument start = MakeStart();
        start.Update();
        ASSERT_TRUE(AppDocuments::GetInstance().RequestClose().has_value());
        start.Update();
        // A mode switch makes the editor's widgets again
        StartDocument again = MakeStart();
        again.Update();
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);

        StartRun();
        StartDocument next = MakeStart();
        next.Update();
        EXPECT_EQ(_document->GetDocumentName(), "first");
    }

    TEST_F(StartDocumentTest, ALastDocumentThatIsGoneGivesTheProductsAndOneWarning) {
        WriteFile(_directory / kStartDocumentFileName, R"({"version": 1, "last": "number/gone"})");
        StartDocument start = MakeStart();
        const LogRecorder log;

        start.Update();

        EXPECT_EQ(_document->GetDocumentName(), "first");
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"number/gone"}), 1u);
    }

    TEST_F(StartDocumentTest, AFileHeldAtTheStartKeepsItsOtherKeysWhenItIsWrittenLater) {
        const Path file = _directory / kStartDocumentFileName;
        const String text = R"({"version": 1, "last": "number/second", "later": 7})";
        WriteFile(file, text);
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        StartDocument start = MakeStart();
        start.Update();
        lock.Unlock();
        EXPECT_EQ(*ReadTextFile(file), text);

        ASSERT_TRUE(AppDocuments::GetInstance().RequestClose().has_value());
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen("number/second").has_value());
        start.Update();

        const String written = *ReadTextFile(file);
        EXPECT_NE(written.find("number/second"), String::npos);
        EXPECT_NE(written.find("later"), String::npos);
    }

    TEST_F(StartDocumentTest, ANewDocumentIsRememberedOnceItIsSaved) {
        StartDocument start = MakeStart();
        start.Update();
        ASSERT_TRUE(AppDocuments::GetInstance().RequestNew(*_document, "third").has_value());
        _document->Set(3);
        start.Update();
        EXPECT_EQ(ReadTextFile(_directory / kStartDocumentFileName)->find("third"), String::npos);

        ASSERT_TRUE(AppDocuments::GetInstance().Save().has_value());
        start.Update();
        EXPECT_NE(ReadTextFile(_directory / kStartDocumentFileName)->find("number/third"), String::npos);
    }

    TEST_F(StartDocumentTest, AProductThatNamesNoneStartsOnTheSceneAndKeepsNothing) {
        StartDocument start = MakeStart("");
        start.Update();
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);

        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen("number/second").has_value());
        start.Update();
        EXPECT_FALSE(GetFileInfo(_directory / kStartDocumentFileName));
    }

    TEST_F(StartDocumentTest, ADocumentThatIsOpenAlreadyStays) {
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen("number/second").has_value());
        StartDocument start = MakeStart();
        start.Update();
        EXPECT_EQ(_document->GetDocumentName(), "second");
    }

}  // namespace BECore::Tests
