#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Restores the default and the active layout of the process after a case that sets them
        class EditorLayoutKindTest : public ::testing::Test {
        protected:
            void TearDown() override {
                SetDefaultEditorLayout(_defaultLayout);
                SetActiveEditorLayout(_activeLayout);
            }

        private:
            EditorLayoutKind _defaultLayout = DefaultEditorLayout();
            EditorLayoutKind _activeLayout = GetActiveEditorLayout();
        };

    }  // namespace

    TEST_F(EditorLayoutKindTest, AutoFollowsTheDefaultOfTheBuild) {
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        EXPECT_EQ(ResolveEditorLayout(EditorLayoutChoice::Auto), EditorLayoutKind::Phone);
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        EXPECT_EQ(ResolveEditorLayout(EditorLayoutChoice::Auto), EditorLayoutKind::Desktop);
    }

    TEST_F(EditorLayoutKindTest, AChosenLayoutIgnoresTheDefaultOfTheBuild) {
        for (const EditorLayoutKind buildDefault : {EditorLayoutKind::Desktop, EditorLayoutKind::Phone}) {
            SetDefaultEditorLayout(buildDefault);
            EXPECT_EQ(ResolveEditorLayout(EditorLayoutChoice::Desktop), EditorLayoutKind::Desktop);
            EXPECT_EQ(ResolveEditorLayout(EditorLayoutChoice::Phone), EditorLayoutKind::Phone);
        }
    }

    TEST_F(EditorLayoutKindTest, TheActiveLayoutIsWhatWasSet) {
        SetActiveEditorLayout(EditorLayoutKind::Phone);
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        SetActiveEditorLayout(EditorLayoutKind::Desktop);
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
    }

}  // namespace BECore::Tests
