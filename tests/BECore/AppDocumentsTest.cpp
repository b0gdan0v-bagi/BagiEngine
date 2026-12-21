#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/TestAppDocument.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class AppDocumentsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                AppDocuments::DestroyInstance();
            }

            static TestAppDocument& AddDocument(PoolString kind) {
                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>(kind);
                TestAppDocument& added = *document;
                added.files[String("first")] = 1;
                added.files[String("second")] = 2;
                EXPECT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
                return added;
            }

            static Vector<EditorDocumentState> CollectAppRows() {
                Vector<EditorDocumentState> rows;
                for (EditorDocumentState& state : CoreManager::GetEditorDocuments().Collect()) {
                    if (state.kind == EditorDocumentKind::AppDocument) {
                        rows.push_back(std::move(state));
                    }
                }
                return rows;
            }
        };

    }  // namespace

    TEST_F(AppDocumentsTest, OpenTakesTheUndoFocusAndCloseGivesItBack) {
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        EXPECT_FALSE(document.TakesSteps());

        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        EXPECT_EQ(documents.GetActive(), &document);
        EXPECT_TRUE(document.TakesSteps());
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsTarget(document));

        ASSERT_TRUE(documents.RequestClose().has_value());
        EXPECT_EQ(documents.GetActive(), nullptr);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
    }

    TEST_F(AppDocumentsTest, AFailedOpenLeavesTheOpenDocument) {
        TestAppDocument& document = AddDocument("number"_intern);
        TestAppDocument& other = AddDocument("other"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());

        EXPECT_FALSE(documents.RequestOpen(document, "missing").has_value());
        EXPECT_FALSE(documents.RequestOpen(other, "missing").has_value());

        EXPECT_EQ(documents.GetActive(), &document);
        EXPECT_EQ(document.GetDocumentName(), "first");
        EXPECT_EQ(document.closes, 0);
    }

    TEST_F(AppDocumentsTest, ADocumentOfAnotherKindReplacesTheOpenOne) {
        TestAppDocument& document = AddDocument("number"_intern);
        TestAppDocument& other = AddDocument("other"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());

        ASSERT_TRUE(documents.RequestNew(other, "third").has_value());

        EXPECT_EQ(documents.GetActive(), &other);
        EXPECT_EQ(document.closes, 1);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsTarget(other));
    }

    TEST_F(AppDocumentsTest, UnsavedChangesWaitForOneOfThreeAnswers) {
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        document.Set(10);

        ASSERT_TRUE(documents.RequestOpen(document, "second").has_value());
        ASSERT_TRUE(documents.HasQuestion());
        documents.AnswerCancel();
        EXPECT_FALSE(documents.HasQuestion());
        EXPECT_EQ(document.GetValue(), 10);

        ASSERT_TRUE(documents.RequestOpen(document, "second").has_value());
        ASSERT_TRUE(documents.AnswerDiscard().has_value());
        EXPECT_EQ(document.GetDocumentName(), "second");
        EXPECT_EQ(document.files[String("first")], 1);

        document.Set(20);
        ASSERT_TRUE(documents.RequestClose().has_value());
        ASSERT_TRUE(documents.AnswerSave().has_value());
        EXPECT_EQ(document.files[String("second")], 20);
        EXPECT_EQ(documents.GetActive(), nullptr);
    }

    TEST_F(AppDocumentsTest, AFailedSaveKeepsTheQuestionAndTheEdits) {
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        document.Set(10);
        document.failSave = true;
        ASSERT_TRUE(documents.RequestClose().has_value());

        EXPECT_FALSE(documents.AnswerSave().has_value());

        EXPECT_TRUE(documents.HasQuestion());
        EXPECT_EQ(documents.GetActive(), &document);
        EXPECT_EQ(document.GetValue(), 10);
    }

    TEST_F(AppDocumentsTest, DiscardBeforeAFailedOpenKeepsTheEdits) {
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        document.Set(10);
        ASSERT_TRUE(documents.RequestOpen(document, "missing").has_value());

        EXPECT_FALSE(documents.AnswerDiscard().has_value());

        EXPECT_FALSE(documents.HasQuestion());
        EXPECT_EQ(document.GetValue(), 10);
        EXPECT_TRUE(document.IsDirty());
    }

    TEST_F(AppDocumentsTest, StepsOnlyWhileTheDocumentIsTheUndoTarget) {
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        document.Set(10);

        EditorUndoRegistry::GetInstance().FocusScene();
        EXPECT_EQ(documents.Step(false), EditResult::NothingToDo);
        EXPECT_EQ(document.GetValue(), 10);

        EditorUndoRegistry::GetInstance().Focus(document);
        EXPECT_EQ(documents.Step(false), EditResult::Applied);
        EXPECT_EQ(document.GetValue(), 1);
        EXPECT_FALSE(document.IsDirty());
        EXPECT_EQ(documents.Step(false), EditResult::NothingToDo);
        EXPECT_EQ(documents.Step(true), EditResult::Applied);
        EXPECT_EQ(document.GetValue(), 10);
    }

    TEST_F(AppDocumentsTest, ABadTakenOrReservedKindIsRefusedWithOneLine) {
        AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        const Array<PoolString, 5> refused = {"number"_intern, "edit"_intern, "Map"_intern, "1map"_intern, PoolString{}};
        for (const PoolString kind : refused) {
            LogRecorder log;
            EXPECT_FALSE(documents.Add(New<TestAppDocument>(kind))) << kind.ToStringView().data();
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u) << kind.ToStringView().data();
        }
        EXPECT_EQ(documents.GetDocuments().size(), 1u);
    }

    TEST_F(AppDocumentsTest, TheOpenDocumentIsARowOfTheEditorState) {
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        EXPECT_TRUE(CollectAppRows().empty());
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        document.Set(10);

        const Vector<EditorDocumentState> rows = CollectAppRows();
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows[0].id, "appDocument:number/first");
        EXPECT_TRUE(rows[0].dirty);
        EXPECT_EQ(rows[0].path, "assets/test_documents/first.txt");
        // Nothing is written yet: the row names the file a save makes
        EXPECT_NE(rows[0].file.find("first.txt"), String::npos);

        ASSERT_TRUE(documents.RequestClose().has_value());
        ASSERT_TRUE(documents.AnswerDiscard().has_value());
        EXPECT_TRUE(CollectAppRows().empty());
    }

    TEST_F(AppDocumentsTest, ADocumentIsFoundByItsClass) {
        class OtherDocument : public TestAppDocument {
        public:
            using TestAppDocument::TestAppDocument;
        };
        TestAppDocument& document = AddDocument("number"_intern);
        AppDocuments& documents = AppDocuments::GetInstance();
        EXPECT_EQ(documents.Find<OtherDocument>(), nullptr);

        IntrusivePtr<OtherDocument> other = New<OtherDocument>("other"_intern);
        OtherDocument* const added = other.Get();
        ASSERT_TRUE(documents.Add(std::move(other)));
        EXPECT_EQ(documents.Find<OtherDocument>(), added);
        EXPECT_EQ(documents.Find<TestAppDocument>(), &document);
    }

}  // namespace BECore::Tests
