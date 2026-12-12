#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        EditorDocuments::Source SourceOfOne(bool dirty) {
            return [dirty](Vector<EditorDocumentState>& out) { out.push_back(EditorDocumentState{String("config:PageLeaveGuard"), EditorDocumentKind::Config, String("PageLeaveGuard"), dirty}); };
        }

    }  // namespace

    TEST(PageLeaveGuardTest, UnsavedIsADirtyDocumentOrADirtyScene) {
        EditorDocuments documents;
        EXPECT_FALSE(HasUnsavedEdits(documents, false));
        // In the Game mode the panels and their sources are gone, the scene's history stays
        EXPECT_TRUE(HasUnsavedEdits(documents, true));

        const EditorDocumentsHandle clean = documents.Add(SourceOfOne(false));
        EXPECT_FALSE(HasUnsavedEdits(documents, false));

        EditorDocuments edited;
        const EditorDocumentsHandle dirty = edited.Add(SourceOfOne(true));
        EXPECT_TRUE(HasUnsavedEdits(edited, false));
    }

    TEST(PageLeaveGuardTest, ALeaveThatWasAgreedToIsNotAskedAbout) {
        EngineEnvironment::EnsureCoreServices();
        const EditorDocumentsHandle dirty = CoreManager::GetEditorDocuments().Add(SourceOfOne(true));
        EXPECT_TRUE(ShouldAskBeforeLeaving());

        SetPageLeaveAllowed(true);
        EXPECT_FALSE(ShouldAskBeforeLeaving());

        SetPageLeaveAllowed(false);
        EXPECT_TRUE(ShouldAskBeforeLeaving());
    }

}  // namespace BECore::Tests
