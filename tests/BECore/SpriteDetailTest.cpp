#include <BECore/SpriteDetailHarness.h>

namespace BECore::Tests {

    namespace {

        using sprite_detail::SelectRequests;

        constexpr int kSteadyFrames = 8;
        /// Longer than ImGui waits before a tooltip
        constexpr int kRestingFrames = 60;

    }  // namespace

    class SpriteDetailTest : public SpriteDetailHarness {};

    TEST_F(SpriteDetailTest, AChosenPictureShowsItsSpritesAndARectDragIsOneStepThatUndoTakesBack) {
        ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
        ASSERT_NO_FATAL_FAILURE(ClickItem("##row"));
        ASSERT_NE(Find("##name"), nullptr);

        ASSERT_NO_FATAL_FAILURE(DragOnThePreview(ImVec2(20.0f, 30.0f), ImVec2(60.0f, 90.0f)));

        EXPECT_EQ(SpriteRect(), Rect(20.0f, 30.0f, 40.0f, 60.0f));
        EXPECT_EQ(SpriteLibraryTestModel::instance->GetHistory().GetStepCount(), 1u);
        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
        Settle();
        EXPECT_EQ(SpriteRect(), Rect(0.0f, 0.0f, 16.0f, 16.0f));
    }

    TEST_F(SpriteDetailTest, APictureListsItsSpritesAloneAndTheLibraryFileListsThemAll) {
        ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
        EXPECT_EQ(CountRows(), 1u);

        ASSERT_NO_FATAL_FAILURE(Choose(kLibraryFile));
        EXPECT_EQ(CountRows(), 2u);
    }

    TEST_F(SpriteDetailTest, NoTwoControlsUnderAPictureShareAnId) {
        ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
        ASSERT_NO_FATAL_FAILURE(ClickItem("##row"));
        // From the bottom up, so an opened section moves none that is still to be opened
        ASSERT_NO_FATAL_FAILURE(ClickItem("###atlasPreview"));
        ASSERT_NO_FATAL_FAILURE(ClickItem("###atlas"));
        ASSERT_NO_FATAL_FAILURE(ClickItem("###slice"));

        Vector<uint32_t> seen;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.label.empty() || item.id == 0) {
                continue;
            }
            EXPECT_EQ(eastl::find(seen.begin(), seen.end(), item.id), seen.end()) << item.label.c_str() << " in " << item.window.c_str();
            seen.push_back(item.id);
        }
    }

    TEST_F(SpriteDetailTest, AClickOnANodeOfTheSceneUnderAPictureAsksForItsSelectionWithoutShowingTheEditor) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
        EXPECT_EQ(Find(" Bystander##sceneUser"), nullptr);
        const SelectRequests requests;

        ASSERT_NO_FATAL_FAILURE(ClickItem(" Marker##sceneUser"));

        EXPECT_EQ(requests.count, 1);
        EXPECT_EQ(requests.node, FindNodeBelow(Require(_scenes->GetActiveScene()).GetRootNode(), "Marker"));
        EXPECT_FALSE(requests.showEditor);
    }

    TEST_F(SpriteDetailTest, SteadyFramesUnderAPictureAllocateNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
        ASSERT_NE(Find(" Marker##sceneUser"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickItem("##row"));
        ASSERT_NE(Find("##tex_preview_drag"), nullptr);

        // The pointer rests on a row: what a resting pointer opens has to stand before frames are counted
        for (int i = 0; i < kRestingFrames; ++i) {
            Frame();
        }

        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(SpriteDetailTest, ThePictureReplacedByAnotherFileGivesTheUndoTargetBack) {
        ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
        ASSERT_NO_FATAL_FAILURE(ClickItem("##row"));
        ASSERT_TRUE(EditorUndoRegistry::GetInstance().IsTarget(*SpriteLibraryTestModel::instance));

        ASSERT_NO_FATAL_FAILURE(Choose(kClick));

        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
        EXPECT_EQ(Find("##name"), nullptr);
    }

}  // namespace BECore::Tests
