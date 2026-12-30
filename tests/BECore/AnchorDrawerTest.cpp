// The drawer of a UIAnchor field and the anchor grid it shares with the "Rect" inspector (Widgets/FieldDrawers), in an ImGui context with no backend.

#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/UI/UIElementStyle.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/FieldDrawers/AnchorGrid.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{600.0f, 880.0f};
        constexpr StringView kCell = "##preset";

        class AnchorDrawerTest : public ::testing::Test, public ImGuiHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                StartImGui({.displaySize = kDisplaySize});
            }

            void TearDown() override {
                StopImGui();
            }

            void OnDraw() override {
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kWindowSize);
                // No title bar: its collapse button would be an item of the window
                ImGui::Begin("Inspector", nullptr, ImGuiWindowFlags_NoDecoration);
                _draw();
                ImGui::End();
            }

            /// `_anchor` as the one field of the inspector
            void DrawAnchorField(const FieldAttributes& attributes = {}) {
                ImGuiPropertyVisitor visitor;
                _changed |= PropVisit::VisitField(visitor, attributes, [&] { return PropVisit::Visit(visitor, _anchor, "anchor"); });
            }

            /// The visible cells of the grid, in drawn order
            [[nodiscard]] Vector<ImVec2> Cells() const {
                Vector<ImVec2> cells;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label) == kCell) {
                        cells.push_back({item.CenterX(), item.CenterY()});
                    }
                }
                return cells;
            }

            /// Clicks the visible item @p index of the inspector window; ImGui gives a closed combo no label to find it by
            void ClickNth(size_t index) {
                Settle();
                const Vector<const ImGuiItemRecord*> items = Matching([](const ImGuiItemRecord& item) { return item.window == "Inspector"; });
                ASSERT_LT(index, items.size()) << "no item " << index;
                ClickItem(*items[index]);
            }

            MoveOnlyFunction<void()> _draw;
            UIAnchor _anchor = UIAnchor::TopLeft;
            bool _changed = false;
        };

    }  // namespace

    TEST_F(AnchorDrawerTest, EveryAnchorIsACellOfTheDropdownAndAClickWritesIt) {
        _draw = [this] { DrawAnchorField(); };
        const auto& anchors = EnumUtils<UIAnchor>::Values();

        for (size_t i = 0; i < anchors.size(); ++i) {
            SCOPED_TRACE(i);
            _anchor = anchors[(i + 1) % anchors.size()];
            _changed = false;

            ClickNth(0);
            const Vector<ImVec2> cells = Cells();
            ASSERT_EQ(cells.size(), anchors.size());
            ClickAt(cells[i]);

            EXPECT_EQ(_anchor, anchors[i]);
            EXPECT_TRUE(_changed);
            EXPECT_TRUE(Cells().empty()) << "the click closes the popup";
        }
    }

    TEST_F(AnchorDrawerTest, AReadOnlyAnchorDoesNotOpen) {
        _draw = [this] { DrawAnchorField({.readOnly = true}); };

        ClickNth(0);

        EXPECT_TRUE(Cells().empty());
        EXPECT_EQ(_anchor, UIAnchor::TopLeft);
    }

    TEST_F(AnchorDrawerTest, TheAnchorOfAUIElementStyleGetsTheDrawer) {
        UIElementStyle style;
        _draw = [&style] {
            ImGuiPropertyVisitor visitor;
            ImGui::SetNextItemOpen(true);
            PropVisit::VisitField(visitor, {}, [&] { return PropVisit::Visit(visitor, style, "style"); });
        };

        ClickNth(2);  // after the node of the style and the checkbox of `visible`
        const Vector<ImVec2> cells = Cells();
        ASSERT_EQ(cells.size(), EnumUtils<UIAnchor>::Values().size());
        ClickAt(cells.back());

        EXPECT_EQ(style.rect.anchor, UIAnchor::Stretch);
    }

    TEST_F(AnchorDrawerTest, TheWholeGridOffersEveryPresetAndAnswersTheOneClicked) {
        const UIAnchorPreset* clicked = nullptr;
        _draw = [&clicked] {
            if (const UIAnchorPreset* preset = DrawAnchorGrid(nullptr)) {
                clicked = preset;
            }
        };
        Settle();
        const Vector<ImVec2> cells = Cells();
        ASSERT_EQ(cells.size(), UIAnchorPresets::All().size());

        // An edge anchor, which no shorthand names
        const UIAnchorPreset& edge = UIAnchorPresets::At(0, UIAnchorPresets::kStretch);
        ClickAt(cells[UIAnchorPresets::kStretch]);

        EXPECT_EQ(clicked, &edge);
        EXPECT_FALSE(AnchorOfPreset(edge).has_value());
    }

    TEST_F(AnchorDrawerTest, ASettledFrameWithTheDropdownOpenAllocatesNothing) {
        _draw = [this] { DrawAnchorField(); };
        ClickNth(0);
        ASSERT_FALSE(Cells().empty());
        _index.Disarm();  // the index copies the labels
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

}  // namespace BECore::Tests
