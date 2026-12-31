#include <BECore/TestAppDocument.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/ToastRecorder.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/AppDocumentsModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class AppDocumentsModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>("number"_intern);
                _document = document.Get();
                _document->files[String("first")] = 1;
                ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
                _model = New<AppDocumentsModel>();
                _model->Initialize();
            }

            void TearDown() override {
                _model.Reset();
                AppDocuments::DestroyInstance();
            }

            template <typename TId>
            bool Command(const TId& id, StringView argument = {}) {
                return _model->RunCommand(id.View(), argument);
            }

            AppDocumentsView& View() {
                return _model->GetView();
            }

            TestAppDocument* _document = nullptr;
            IntrusivePtr<AppDocumentsModel> _model;
        };

    }  // namespace

    TEST_F(AppDocumentsModelTest, TheDialogListsWhatThereIsAndClosesOnAnOpen) {
        ASSERT_TRUE(Command(EditorCommandIds::kDocumentBrowse));
        ASSERT_TRUE(View().browseOpen);
        ASSERT_EQ(View().kinds.size(), 1u);
        EXPECT_EQ(View().kinds[0].kind, "number");
        ASSERT_EQ(View().rows.size(), 1u);
        EXPECT_EQ(View().rows[0].id, "number/first");

        ASSERT_TRUE(Command(EditorCommandIds::kDocumentOpen, View().rows[0].id));

        EXPECT_FALSE(View().browseOpen);
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), _document);
    }

    TEST_F(AppDocumentsModelTest, NewTakesTheNameFromTheDialogAndARefusalStaysInIt) {
        Command(EditorCommandIds::kDocumentBrowse);
        View().newName = "first";
        Command(EditorCommandIds::kDocumentNew, "number");

        EXPECT_TRUE(View().browseOpen);
        EXPECT_FALSE(View().error.empty());
        EXPECT_EQ(View().error, "The name is taken");
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);

        View().newName = "other";
        Command(EditorCommandIds::kDocumentNew, "number");
        EXPECT_FALSE(View().browseOpen);
        EXPECT_EQ(_document->GetDocumentName(), "other");
    }

    TEST_F(AppDocumentsModelTest, ARefusalWithNoDialogIsAToast) {
        const ToastRecorder toasts;
        Command(EditorCommandIds::kDocumentOpen, "number/missing");
        Command(EditorCommandIds::kDocumentOpen, "nothing/first");
        Command(EditorCommandIds::kDocumentNew, "nothing");

        EXPECT_EQ(toasts.recorded.size(), 3u);
        EXPECT_EQ(toasts.Count(ToastLevel::Warning), 3u);
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);
    }

    TEST_F(AppDocumentsModelTest, AnUnknownNameOverUnsavedEditsIsAToastAndNoQuestion) {
        const ToastRecorder toasts;
        Command(EditorCommandIds::kDocumentOpen, "number/first");
        _document->Set(5);

        Command(EditorCommandIds::kDocumentOpen, "number/missing");

        EXPECT_FALSE(View().confirmOpen);
        EXPECT_EQ(toasts.Count(ToastLevel::Warning), 1u);
    }

    TEST_F(AppDocumentsModelTest, AnUnsavedDocumentAsksAndAFailedSaveKeepsTheQuestion) {
        Command(EditorCommandIds::kDocumentOpen, "number/first");
        _document->Set(5);
        Command(EditorCommandIds::kDocumentBrowse);

        Command(EditorCommandIds::kDocumentClose);

        EXPECT_TRUE(View().confirmOpen);
        EXPECT_FALSE(View().browseOpen) << "the question is not under another modal";
        EXPECT_EQ(View().confirmText, "Test Number 'first' has unsaved changes.");

        _document->failSave = true;
        Command(EditorCommandIds::kDocumentUnsavedSave);
        EXPECT_TRUE(View().confirmOpen);
        EXPECT_EQ(View().confirmError, "The disk is full");

        _document->failSave = false;
        Command(EditorCommandIds::kDocumentUnsavedSave);
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_EQ(_document->files[String("first")], 5);
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);
    }

    TEST_F(AppDocumentsModelTest, UndoAndRedoAreItsOwnOnlyWhileTheDocumentIsTheUndoTarget) {
        Command(EditorCommandIds::kDocumentOpen, "number/first");
        _document->Set(5);

        EXPECT_TRUE(Command(EditorCommandIds::kEditUndo));
        EXPECT_EQ(_document->GetValue(), 1);
        EXPECT_TRUE(Command(EditorCommandIds::kEditRedo));
        EXPECT_EQ(_document->GetValue(), 5);

        EditorUndoRegistry::GetInstance().FocusScene();
        EXPECT_FALSE(Command(EditorCommandIds::kEditUndo));
        EXPECT_EQ(_document->GetValue(), 5);
    }

    TEST_F(AppDocumentsModelTest, ARefusedSaveAsksInItsOwnPopupAndOnlyThenTakesItsAnswers) {
        // The document writes no file: it appearing is the change on disk
        const TestTempFolder folder("app_documents_model");
        _document->documentFiles.push_back(String(folder.Root().View()) + "/number.txt");
        Command(EditorCommandIds::kDocumentOpen, "number/first");
        _document->Set(5);

        Command(EditorCommandIds::kDocumentReload);
        EXPECT_EQ(_document->GetValue(), 5) << "nothing was refused yet";

        folder.Write("number.txt", "100");
        Command(EditorCommandIds::kDocumentClose);
        Command(EditorCommandIds::kDocumentUnsavedSave);
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_TRUE(View().saveRefusedOpen);

        Command(EditorCommandIds::kDocumentSaveOverDisk);
        EXPECT_FALSE(View().saveRefusedOpen);
        EXPECT_EQ(_document->files[String("first")], 5);
    }

}  // namespace BECore::Tests
