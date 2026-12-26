#include <BECore/AssetFakePanel.h>
#include <BECore/Control/ControlService.h>
#include <BECore/PanelWidgetHarness.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Widgets/PanelAssets/PanelRootControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kChatAsset = R"(<PanelAsset id="Chat" title="Chat" open="true">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelInput" id="title" bind="p.title"/>
  </elements>
</PanelAsset>)";

    }  // namespace

    /// `places` of `editor_panels {}` over the real layout widget
    class PanelRootControlPlacesTest : public PanelWidgetHarness {
    protected:
        void SetUp() override {
            PanelWidgetHarness::SetUp();
            RegisterPanelRootControl(_service);
        }

        void TearDown() override {
            UnregisterPanelRootControl(_service);
            PanelWidgetHarness::TearDown();
        }

        ControlReply List() {
            ControlReply reply;
            _service.Post(MakeRequestText(++_lastId, "editor_panels", StringView()), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
            _service.Drain();
            return reply;
        }

        static JsonView Row(const ControlReply& reply, StringView id) {
            for (const JsonView row : MemberOf(reply.Result(), "places").Items()) {
                if (StringOf(row, "id") == id) {
                    return row;
                }
            }
            return JsonView();
        }

        ControlService _service;
        int64_t _lastId = 0;
    };

    TEST_F(PanelRootControlPlacesTest, TheRowsFollowAMoveAPinAndACoveredTab) {
        _notes->open = true;
        _sheet->open = true;
        Settle();
        const ControlReply covered = List();
        ASSERT_TRUE(covered.IsOk()) << covered.Text().data();
        EXPECT_EQ(StringOf(Row(covered, "Notes"), "place"), "Bottom");
        EXPECT_NE(BoolOf(Row(covered, "Notes"), "front"), BoolOf(Row(covered, "Sheet"), "front")) << "one tab covers the other";

        Run(EditorCommandIds::kViewMovePanelLeft);
        Run(EditorCommandIds::kViewPinPanel, "Sheet");
        const ControlReply moved = List();

        const JsonView notes = Row(moved, "Notes");
        EXPECT_EQ(StringOf(notes, "place"), "Left");
        EXPECT_EQ(BoolOf(notes, "open"), true);
        EXPECT_EQ(BoolOf(notes, "front"), true);
        EXPECT_EQ(BoolOf(notes, "pinned"), false);
        EXPECT_EQ(BoolOf(Row(moved, "Sheet"), "pinned"), true);
        EXPECT_EQ(BoolOf(Row(moved, "Sheet"), "front"), true) << "alone under the viewport now";

        Run(EditorCommandIds::kViewMovePanelRight);
        EXPECT_EQ(StringOf(Row(List(), "Notes"), "place"), "Right");
    }

    TEST_F(PanelRootControlPlacesTest, TheLayoutNamesTheWorkspaceTheChatColumnTheSizesAndTheTabsInOrder) {
        Run(EditorCommandIds::kWorkspaceScene);
        Run(EditorCommandIds::kViewPinPanel, "Sheet");
        _notes->open = true;
        Settle();

        const ControlReply reply = List();
        const JsonView layout = MemberOf(reply.Result(), "layout");

        EXPECT_EQ(StringOf(layout, "workspace"), "Scene");
        EXPECT_EQ(BoolOf(layout, "chatShown"), true);
        for (const char* const size : {"leftWidth", "rightWidth", "bottomHeight", "rightBottomHeight"}) {
            const Optional<double> share = MemberOf(layout, size).AsDouble();
            ASSERT_TRUE(share.has_value()) << size;
            EXPECT_GT(*share, 0.0) << size;
        }
        Vector<String> rail;
        for (const JsonView id : MemberOf(layout, "rail").Items()) {
            rail.emplace_back(id.Text().value_or(StringView()));
        }
        EXPECT_EQ(rail, (Vector<String>{"Sheet", "Notes"})) << "the pinned one first, then the open one";
    }

    TEST_F(PanelRootControlPlacesTest, APagedLayoutHasNoFrontAndARefusedPanelKeepsItsRow) {
        WindowedPanel chat("NewChatPanel"_intern);
        AssetFakePanel refused("NewChatPanel", "", kChatAsset);
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(refused);
        Run(EditorCommandIds::kViewLayoutPhone, "");
        _notes->open = true;
        Settle();

        const ControlReply reply = List();

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(MemberOf(reply.Result(), "panels").Size(), 0u);
        EXPECT_EQ(StringOf(Row(reply, "NewChatPanel"), "place"), "Bottom");
        EXPECT_EQ(BoolOf(Row(reply, "Notes"), "open"), true);
        EXPECT_FALSE(BoolOf(Row(reply, "Notes"), "front").has_value());
    }

}  // namespace BECore::Tests
