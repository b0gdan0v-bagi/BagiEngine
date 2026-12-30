#include <BECore/PanelWidgetHarness.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadyFrames = 4;
        constexpr StringView kButtonLabels[] = {"##panelLeft", "##panelBottom", "##panelRight", "##panelWindow", "##panelPin"};

    }  // namespace

    /// The header buttons of two panels of the real dock, pressed with the mouse of an ImGui context with no backend
    class PanelHeaderTest : public PanelWidgetHarness {
    protected:
        /// Opens both as tabs under the viewport, `Sheet` the one that is seen
        void OpenBoth() {
            _notes->open = true;
            Settle();
            _sheet->open = true;
            Settle();
        }

        /// The header buttons on screen, from the left
        [[nodiscard]] Vector<const ImGuiItemRecord*> Buttons() const {
            Vector<const ImGuiItemRecord*> buttons =
                Matching([](const ImGuiItemRecord& item) { return eastl::find(eastl::begin(kButtonLabels), eastl::end(kButtonLabels), StringView(item.label)) != eastl::end(kButtonLabels); });
            eastl::sort(buttons.begin(), buttons.end(), [](const ImGuiItemRecord* left, const ImGuiItemRecord* right) { return left->minX < right->minX; });
            return buttons;
        }

        [[nodiscard]] Vector<String> Labels() const {
            Vector<String> labels;
            for (const ImGuiItemRecord* button : Buttons()) {
                labels.push_back(button->label);
            }
            return labels;
        }

        void MoveMouse(ImVec2 position) {
            ImGui::GetIO().AddMousePosEvent(position.x, position.y);
            Settle();
        }

        void HoldMouse(bool down) {
            ImGui::GetIO().AddMouseButtonEvent(0, down);
            Settle();
        }

        [[nodiscard]] static const ImGuiWindow& Window(const char* name) {
            return *ImGui::FindWindowByName(name);
        }
    };

    TEST_F(PanelHeaderTest, ThePanelThatIsSeenHasAButtonForEachOtherPlaceAndAPinAtTheEndOfItsTabBar) {
        OpenBoth();

        EXPECT_EQ(Labels(), (Vector<String>{"##panelLeft", "##panelRight", "##panelWindow", "##panelPin"}));
        const ImGuiDockNode* const node = Window("Sheet").DockNode;
        ASSERT_NE(node, nullptr);
        const ImGuiItemRecord* const pin = Find("##panelPin");
        ASSERT_NE(pin, nullptr);
        EXPECT_GT(pin->maxX, node->Pos.x + node->Size.x - ImGui::GetFrameHeight() * 2.0f);
        EXPECT_LE(pin->maxX, node->Pos.x + node->Size.x);
        EXPECT_LT(pin->minY, node->Pos.y + ImGui::GetFrameHeight());
    }

    TEST_F(PanelHeaderTest, APressMovesThePanelThatIsSeenAndItsNewHeaderHasTheOtherPlaces) {
        OpenBoth();

        ASSERT_NO_FATAL_FAILURE(Click("##panelLeft"));
        EXPECT_NE(Window("Sheet").DockNode, Window("Notes").DockNode);
        EXPECT_LT(Window("Sheet").Pos.x, Window("Notes").Pos.x);
        // Both are seen now: the one on the left and the one that stayed below
        EXPECT_EQ(Labels(), (Vector<String>{"##panelBottom", "##panelRight", "##panelWindow", "##panelPin", "##panelLeft", "##panelRight", "##panelWindow", "##panelPin"}));
    }

    TEST_F(PanelHeaderTest, AWindowOfItsOwnHasItsButtonsOnItsTitleLeftOfTheCloseButton) {
        _notes->open = true;
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("##panelWindow"));
        const ImGuiWindow& notes = Window("Notes");
        ASSERT_EQ(notes.DockNode, nullptr);
        EXPECT_EQ(Labels(), (Vector<String>{"##panelLeft", "##panelBottom", "##panelRight", "##panelPin"}));
        const ImGuiItemRecord* const pin = Find("##panelPin");
        ASSERT_NE(pin, nullptr);
        EXPECT_LE(pin->maxX, notes.Pos.x + notes.Size.x - ImGui::GetFontSize());
        EXPECT_LE(pin->maxY, notes.Pos.y + ImGui::GetFrameHeight());

        ASSERT_NO_FATAL_FAILURE(Click("##panelBottom"));
        EXPECT_NE(Window("Notes").DockNode, nullptr);
        EXPECT_EQ(Labels(), (Vector<String>{"##panelLeft", "##panelRight", "##panelWindow", "##panelPin"}));
    }

    TEST_F(PanelHeaderTest, ACollapsedWindowKeepsItsButtons) {
        _notes->open = true;
        Settle();
        Run(EditorCommandIds::kViewMovePanelWindow);
        ImGui::SetWindowCollapsed("Notes", true);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("##panelLeft"));
        EXPECT_NE(Window("Notes").DockNode, nullptr);
    }

    TEST_F(PanelHeaderTest, ThePinGoesOnceThePanelIsPinned) {
        _notes->open = true;
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("##panelPin"));
        EXPECT_EQ(Labels(), (Vector<String>{"##panelLeft", "##panelRight", "##panelWindow"}));
        const Span<const PanelListRow> rows = _widget->GetPanelPlaces();
        const auto notes = eastl::find_if(rows.begin(), rows.end(), [](const PanelListRow& row) { return row.id == "Notes"_intern; });
        ASSERT_NE(notes, rows.end());
        EXPECT_EQ(notes->pinned, Optional<bool>(true));
        EXPECT_TRUE(_notes->open) << "a press on a button is none on the close button";
    }

    TEST_F(PanelHeaderTest, ATabIsStillDraggedOutOfItsBar) {
        OpenBoth();
        const ImGuiWindow& sheet = Window("Sheet");
        const ImRect tab = sheet.DC.DockTabItemRect;

        MoveMouse(tab.GetCenter());
        HoldMouse(true);
        MoveMouse(ImVec2(400.0f, 200.0f));
        HoldMouse(false);

        EXPECT_EQ(Window("Sheet").DockNode, nullptr);
        EXPECT_EQ(Labels(), (Vector<String>{"##panelLeft", "##panelRight", "##panelWindow", "##panelPin", "##panelLeft", "##panelBottom", "##panelRight", "##panelPin"}));
    }

    TEST_F(PanelHeaderTest, ASteadyFrameWithTheButtonsAllocatesNothing) {
        OpenBoth();
        Run(EditorCommandIds::kViewMovePanelWindow, "Sheet");
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Settle();
            }
        });
    }

    TEST_F(PanelHeaderTest, APagedLayoutHasNoButtons) {
        Stop();
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        Start();
        OpenBoth();

        EXPECT_TRUE(Buttons().empty());
    }

}  // namespace BECore::Tests
