#include <BECore/PanelWidgetHarness.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr auto kNotes = "Notes"_intern;

        class ToastCount : public SubscriptionHolder {
        public:
            ToastCount() {
                Subscribe<EditorToastEvent, &ToastCount::OnToast>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                warnings += event.level == ToastLevel::Warning ? 1 : 0;
            }

            int warnings = 0;
        };

    }  // namespace

    /// The `view.movePanel*`, `view.pinPanel` and `view.unpinPanel` rows over the real layout widget: what they store and show
    class PanelDockCommandTest : public PanelWidgetHarness {
    protected:
        /// What `panels.json` holds after the last Settle
        [[nodiscard]] PanelShellModel Stored() const {
            PanelShellModel model(_directory);
            EXPECT_TRUE(model.Load());
            const PanelCatalogEntry entry{kNotes, "Notes", "Notes", {}, {}, PanelPlace::Bottom, 0, nullptr};
            model.SetPanels({&entry, 1});
            return model;
        }

        ToastCount _toasts;
    };

    TEST_F(PanelDockCommandTest, EachMoveOpensAClosedPanelAndKeepsItsPlaceOverARestart) {
        using namespace EditorCommandIds;
        const Pair<PoolString, PanelPlace> moves[] = {
            {kViewMovePanelLeft, PanelPlace::Left}, {kViewMovePanelRight, PanelPlace::Right}, {kViewMovePanelWindow, PanelPlace::Window}, {kViewMovePanelBottom, PanelPlace::Bottom}};
        for (const auto& [command, place] : moves) {
            _notes->open = false;
            Settle();

            Run(command);

            EXPECT_TRUE(_notes->open) << command.CStr();
            EXPECT_EQ(Stored().GetPlace(kNotes), place) << command.CStr();
        }
        Run(kViewMovePanelLeft);

        Stop();
        Start();

        EXPECT_TRUE(_notes->open);
        EXPECT_EQ(Stored().GetPlace(kNotes), PanelPlace::Left);
        EXPECT_EQ(_toasts.warnings, 0);
    }

    TEST_F(PanelDockCommandTest, APinAndAnUnpinAreStoredAndLeaveTheOpenFlag) {
        using namespace EditorCommandIds;
        Run(kViewPinPanel);
        EXPECT_TRUE(Stored().IsPinned(kNotes));
        EXPECT_FALSE(_notes->open);

        _notes->open = true;
        Run(kViewUnpinPanel);
        EXPECT_FALSE(Stored().IsPinned(kNotes));
        EXPECT_TRUE(_notes->open);
    }

    TEST_F(PanelDockCommandTest, AnIdWithNoPlaceIsOneToastAndOneWarningAndChangesNothing) {
        const LogRecorder log;

        Run(EditorCommandIds::kViewMovePanelLeft, "Viewport");
        Run(EditorCommandIds::kViewPinPanel, "NoSuchPanelOfThisTest");
        LogEvent::Flush();

        EXPECT_EQ(_toasts.warnings, 2);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no panel that can be moved or pinned"}), 2u);
        EXPECT_FALSE(_notes->open);
    }

    TEST_F(PanelDockCommandTest, APagedLayoutTakesNoMoveAndNoPin) {
        Run(EditorCommandIds::kViewLayoutPhone, "");
        const int before = _toasts.warnings;

        Run(EditorCommandIds::kViewMovePanelLeft);
        Run(EditorCommandIds::kViewPinPanel);

        EXPECT_EQ(_toasts.warnings, before + 2);
        EXPECT_FALSE(_notes->open);
        Run(EditorCommandIds::kViewLayoutDesktop, "");
        EXPECT_FALSE(Stored().IsPinned(kNotes));
        EXPECT_EQ(Stored().GetPlace(kNotes), PanelPlace::Bottom);
    }

}  // namespace BECore::Tests
