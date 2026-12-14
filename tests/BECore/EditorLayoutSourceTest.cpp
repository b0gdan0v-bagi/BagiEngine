#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelCondition.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorLayoutSource.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// What a `visible` of an asset says about the source `layout` now; @p whenUnreadable is what a term that cannot be read counts as
        bool Evaluate(StringView condition, bool whenUnreadable) {
            const auto parsed = ParsePanelCondition(condition);
            EXPECT_TRUE(parsed.has_value()) << String(condition).c_str();
            if (!parsed) {
                return false;
            }
            PanelBindingReader reader;
            String scratch;
            return EvaluatePanelCondition(reader, PanelDataSources::GetInstance(), *parsed, whenUnreadable, scratch);
        }

    }  // namespace

    TEST(EditorLayoutSourceTest, AnAssetReadsTheLayoutThroughTheNamedSourceAndItFollowsSet) {
        EditorLayoutSource source;

        source.Set(EditorLayoutKind::Desktop);
        EXPECT_FALSE(Evaluate("layout.phone", true));
        EXPECT_TRUE(Evaluate("layout.desktop", false));
        EXPECT_TRUE(Evaluate("!layout.phone", false));

        source.Set(EditorLayoutKind::Phone);
        EXPECT_TRUE(Evaluate("layout.phone", false));
        EXPECT_FALSE(Evaluate("layout.desktop", true));
        EXPECT_FALSE(Evaluate("!layout.phone", true));
    }

    TEST(EditorLayoutSourceTest, TheSourceIsDesktopUntilSet) {
        EditorLayoutSource source;

        EXPECT_FALSE(source.GetView().phone);
        EXPECT_TRUE(source.GetView().desktop);
    }

    TEST(EditorLayoutSourceTest, TheHandleUnregistersTheNameWhenTheObjectDies) {
        {
            EditorLayoutSource source;
            EXPECT_TRUE(PanelDataSources::GetInstance().Contains("layout"));
        }

        EXPECT_FALSE(PanelDataSources::GetInstance().Contains("layout"));
        // A host with no layout widget reads a term it cannot read as true, so every block of an asset shows there
        EXPECT_TRUE(Evaluate("!layout.phone", true));
        EXPECT_TRUE(Evaluate("layout.phone", true));
    }

}  // namespace BECore::Tests
