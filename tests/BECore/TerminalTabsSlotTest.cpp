// The tab strip of the Terminal panel in an ImGui context with no backend: what it shows of a TerminalTabs and what its clicks change.

#include <BECore/Input/ImGuiItemIndex.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Wait.h>
#include <Events/SubscriptionHolder.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/TerminalTabsSlot.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{900.0f, 300.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr uint32_t kShortGraceMs = 300;
        constexpr StringView kAdd = "+";
        constexpr StringView kList = "v";
        constexpr const char* kBarId = "##terminalTabs";

        Vector<String> Script(StringView script) {
            return {"/bin/sh", "-c", String(script)};
        }

        String TabLabel(StringView title, TerminalTabId id) {
            return Format("{}###tab{}", title, id);
        }

    }  // namespace

    class TerminalTabsSlotTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _tabs.SetWorkingDirectory("/tmp");
            _tabs.SetKillGraceMs(kShortGraceMs);
            _tabs.SetProgram(Script("read x"));
            _tabs.SetEnvironmentSource([this]() -> Optional<AgentChatTerminalEnvironment> {
                ++_issued;
                return AgentChatTerminalEnvironment{"http://127.0.0.1:1/mcp", "token", Format("terminal-{}", _issued)};
            });
            _tabs.SetRevokeSink([](StringView) {});
            _tabs.SetProgramFinder([this](StringView name) -> Optional<String> {
                ++_described;
                return name == "claude" && !_claudeMissing ? Optional<String>("/usr/bin/claude") : std::nullopt;
            });
            _slot.Register();
        }

        void TearDown() override {
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _tabs.Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            if (ImGui::Begin("TerminalTabsTest", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize)) {
                PanelSlotDraw* const slot = PanelSlots::GetInstance().Find("terminalTabs");
                ASSERT_NE(slot, nullptr);
                (*slot)();
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        TerminalTabId AddShell() {
            const std::expected<TerminalTabId, String> added = _tabs.Add(TerminalLauncherKind::Shell);
            EXPECT_TRUE(added);
            Settle();
            return added ? *added : 0;
        }

        /// The strip's own bookkeeping: ImGui reports no label for a tab or a tab button, so they are found by the id the slot gives them
        ImGuiTabItem* FindTabItem(StringView ident) const {
            ImGuiWindow* const window = ImGui::FindWindowByName("TerminalTabsTest");
            if (window == nullptr) {
                return nullptr;
            }
            ImGuiTabBar* const bar = ImGui::GetCurrentContext()->TabBars.GetByKey(window->GetID(kBarId));
            return bar != nullptr ? ImGui::TabBarFindTabByID(bar, ImHashStr(ident.data(), ident.size(), bar->ID)) : nullptr;
        }

        /// The tab's name as the slot gave it (`<title>###tab<id>`), empty when there is no such tab
        String TabName(TerminalTabId id) const {
            ImGuiWindow* const window = ImGui::FindWindowByName("TerminalTabsTest");
            ImGuiTabBar* const bar = window != nullptr ? ImGui::GetCurrentContext()->TabBars.GetByKey(window->GetID(kBarId)) : nullptr;
            ImGuiTabItem* const tab = FindTabItem(Format("###tab{}", id));
            return bar != nullptr && tab != nullptr ? String(ImGui::TabBarGetTabName(bar, tab)) : String();
        }

        /// The tab the bar itself shows as selected
        String BarSelection() const {
            ImGuiWindow* const window = ImGui::FindWindowByName("TerminalTabsTest");
            ImGuiTabBar* const bar = window != nullptr ? ImGui::GetCurrentContext()->TabBars.GetByKey(window->GetID(kBarId)) : nullptr;
            ImGuiTabItem* const tab = bar != nullptr ? ImGui::TabBarFindTabByID(bar, bar->SelectedTabId) : nullptr;
            return tab != nullptr ? String(ImGui::TabBarGetTabName(bar, tab)) : String();
        }

        /// The click on the X of a tab: the close button sits at the right end of the tab, inside its width
        void ClickCloseOfTab(TerminalTabId id) {
            ImGuiTabItem* const tab = FindTabItem(Format("###tab{}", id));
            ASSERT_NE(tab, nullptr);
            ImGuiWindow* const window = ImGui::FindWindowByName("TerminalTabsTest");
            ImGuiTabBar* const bar = ImGui::GetCurrentContext()->TabBars.GetByKey(window->GetID(kBarId));
            const float closeSize = ImGui::GetFontSize() * 0.5f;
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(bar->BarRect.Min.x + tab->Offset + tab->Width - ImGui::GetStyle().FramePadding.x - closeSize, (bar->BarRect.Min.y + bar->BarRect.Max.y) * 0.5f);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        void ClickTabItem(StringView ident, int button = 0) {
            ImGuiTabItem* const tab = FindTabItem(ident);
            ASSERT_NE(tab, nullptr) << String(ident).c_str();
            ImGuiWindow* const window = ImGui::FindWindowByName("TerminalTabsTest");
            ImGuiTabBar* const bar = ImGui::GetCurrentContext()->TabBars.GetByKey(window->GetID(kBarId));
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(bar->BarRect.Min.x + tab->Offset + tab->Width * 0.5f, (bar->BarRect.Min.y + bar->BarRect.Max.y) * 0.5f);
            Frame();
            io.AddMouseButtonEvent(button, true);
            Frame();
            io.AddMouseButtonEvent(button, false);
            Settle();
        }

        void ClickTab(TerminalTabId id, int button = 0) {
            ClickTabItem(Format("###tab{}", id), button);
        }

        const ImGuiItemRecord* Find(StringView label) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label == label) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView label, int button = 0) {
            const ImGuiItemRecord* item = Find(label);
            ASSERT_NE(item, nullptr) << String(label).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(button, true);
            Frame();
            io.AddMouseButtonEvent(button, false);
            Settle();
        }

        void DoubleClickTab(TerminalTabId id) {
            ImGuiTabItem* const tab = FindTabItem(Format("###tab{}", id));
            ASSERT_NE(tab, nullptr);
            ImGuiWindow* const window = ImGui::FindWindowByName("TerminalTabsTest");
            ImGuiTabBar* const bar = ImGui::GetCurrentContext()->TabBars.GetByKey(window->GetID(kBarId));
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(bar->BarRect.Min.x + tab->Offset + tab->Width * 0.5f, (bar->BarRect.Min.y + bar->BarRect.Max.y) * 0.5f);
            Frame();
            for (int i = 0; i < 2; ++i) {
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMouseButtonEvent(0, false);
                Frame();
            }
            Settle();
        }

        /// The click on "v", then the list is on screen
        void OpenList() {
            ASSERT_NO_FATAL_FAILURE(ClickTabItem(kList));
        }

        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        int _issued = 0;
        int _described = 0;
        bool _claudeMissing = false;
        TerminalTabs _tabs;
        TerminalTabsSlot _slot{_tabs};
    };

    TEST_F(TerminalTabsSlotTest, EachTabIsOneItemWhoseIdIsTheTabsWhateverItsTitle) {
        const TerminalTabId first = AddShell();
        const TerminalTabId second = AddShell();
        EXPECT_EQ(TabName(first), TabLabel("sh", first));
        EXPECT_EQ(TabName(second), TabLabel("sh", second));

        ASSERT_TRUE(_tabs.Rename(second, "build"));
        Settle();
        EXPECT_EQ(TabName(second), TabLabel("build", second));
        EXPECT_NE(TabName(second), TabLabel("sh", second));
    }

    TEST_F(TerminalTabsSlotTest, AnEndedProgramSaysSoOnItsTab) {
        _tabs.SetProgram(Script("exit 0"));
        const TerminalTabId id = AddShell();
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return _tabs.FindView(id)->phase == TerminalSessionPhase::Exited;
        }));
        Settle();
        EXPECT_EQ(TabName(id), TabLabel("sh (ended)", id));
    }

    TEST_F(TerminalTabsSlotTest, AClickOnATabSelectsItAndAChangeMadeInCodeIsKept) {
        const TerminalTabId first = AddShell();
        const TerminalTabId second = AddShell();
        ASSERT_EQ(_tabs.GetActive(), second);

        ASSERT_NO_FATAL_FAILURE(ClickTab(first));
        EXPECT_EQ(_tabs.GetActive(), first);

        ASSERT_TRUE(_tabs.Select(second));
        Settle();
        EXPECT_EQ(_tabs.GetActive(), second) << "the bar must follow the list, not overwrite it";
    }

    TEST_F(TerminalTabsSlotTest, KeepingATabWhoseCloseWasAskedLeavesTheBarOnIt) {
        AddShell();
        const TerminalTabId second = AddShell();
        ASSERT_EQ(_tabs.GetActive(), second);

        ASSERT_NO_FATAL_FAILURE(ClickCloseOfTab(second));
        ASSERT_EQ(_tabs.GetPendingClose(), second) << "the program runs: the close waits for an answer";
        _tabs.CancelClose();
        Settle();
        EXPECT_EQ(_tabs.GetActive(), second);
        EXPECT_EQ(BarSelection(), TabLabel("sh", second));
        EXPECT_EQ(_tabs.GetCount(), 2u);
    }

    TEST_F(TerminalTabsSlotTest, ARightClickOnAnotherTabLeavesTheBarAndTheListOnTheSameTab) {
        const TerminalTabId first = AddShell();
        const TerminalTabId second = AddShell();
        ASSERT_EQ(_tabs.GetActive(), second);

        ASSERT_NO_FATAL_FAILURE(ClickTab(first, 1));
        ASSERT_TRUE(_tabs.GetActive());
        EXPECT_EQ(BarSelection(), TabLabel("sh", *_tabs.GetActive()));
    }

    TEST_F(TerminalTabsSlotTest, ThePlusStartsATabOfTheLastChoice) {
        AddShell();
        ASSERT_NO_FATAL_FAILURE(ClickTabItem(kAdd));
        ASSERT_EQ(_tabs.GetCount(), 2u);
        EXPECT_EQ(_tabs.GetView(1).kind, TerminalLauncherKind::Shell);

        _tabs.SetLauncherChoice(TerminalLauncherKind::Claude);
        ASSERT_NO_FATAL_FAILURE(ClickTabItem(kAdd));
        ASSERT_EQ(_tabs.GetCount(), 3u);
        EXPECT_EQ(_tabs.GetView(2).kind, TerminalLauncherKind::Claude);
        EXPECT_EQ(_tabs.GetActive(), _tabs.GetView(2).id);
    }

    TEST_F(TerminalTabsSlotTest, ChoosingFromTheListStartsThatTabAndRemembersTheChoice) {
        AddShell();
        ASSERT_NO_FATAL_FAILURE(OpenList());
        ASSERT_NO_FATAL_FAILURE(Click("Claude"));

        ASSERT_EQ(_tabs.GetCount(), 2u);
        EXPECT_EQ(_tabs.GetView(1).kind, TerminalLauncherKind::Claude);
        EXPECT_EQ(_tabs.GetLauncherChoice(), TerminalLauncherKind::Claude);
        EXPECT_EQ(TabName(_tabs.GetView(1).id), TabLabel("Claude", _tabs.GetView(1).id));
    }

    TEST_F(TerminalTabsSlotTest, ALauncherWhoseProgramIsMissingCannotBeChosen) {
        _claudeMissing = true;
        AddShell();
        ASSERT_NO_FATAL_FAILURE(OpenList());
        ASSERT_NO_FATAL_FAILURE(Click("Claude"));

        EXPECT_EQ(_tabs.GetCount(), 1u);
        EXPECT_EQ(_tabs.GetLauncherChoice(), TerminalLauncherKind::Shell);
        EXPECT_EQ(_issued, 1) << "no client is issued for a tab that was not started";
    }

    TEST_F(TerminalTabsSlotTest, AtTheCapNeitherThePlusNorTheListAddsATab) {
        for (size_t i = 0; i < kMaxTerminalTabs; ++i) {
            AddShell();
        }
        ASSERT_TRUE(_tabs.IsFull());

        ASSERT_NO_FATAL_FAILURE(ClickTabItem(kAdd));
        ASSERT_NO_FATAL_FAILURE(ClickTabItem(kList));
        EXPECT_EQ(Find("Shell"), nullptr) << "the list does not open at the cap";
        EXPECT_EQ(_tabs.GetCount(), kMaxTerminalTabs);
    }

    TEST_F(TerminalTabsSlotTest, ADoubleClickStartsTheRenameOfThatTab) {
        const TerminalTabId first = AddShell();
        AddShell();

        ASSERT_NO_FATAL_FAILURE(DoubleClickTab(first));
        EXPECT_EQ(_tabs.GetRenaming(), first);
    }

    TEST_F(TerminalTabsSlotTest, TheContextMenuOfATabRenamesRestartsAndAsksToCloseIt) {
        const TerminalTabId id = AddShell();
        ASSERT_EQ(_issued, 1);

        ASSERT_NO_FATAL_FAILURE(ClickTab(id, 1));
        ASSERT_NO_FATAL_FAILURE(Click("Restart"));
        EXPECT_EQ(_issued, 2);

        ASSERT_NO_FATAL_FAILURE(ClickTab(id, 1));
        ASSERT_NO_FATAL_FAILURE(Click("Rename"));
        EXPECT_EQ(_tabs.GetRenaming(), id);

        ASSERT_NO_FATAL_FAILURE(ClickTab(id, 1));
        ASSERT_NO_FATAL_FAILURE(Click("Close"));
        EXPECT_EQ(_tabs.GetPendingClose(), id) << "the program still runs: the close waits for an answer";
        EXPECT_EQ(_tabs.GetCount(), 1u);
    }

    TEST_F(TerminalTabsSlotTest, TheLauncherListIsDescribedOncePerOpeningNotPerFrame) {
        AddShell();
        const int before = _described;

        ASSERT_NO_FATAL_FAILURE(OpenList());
        const int opened = _described;
        EXPECT_GT(opened, before) << "the press on \"v\" looks the programs up";
        ASSERT_NE(Find("Claude"), nullptr);

        for (int i = 0; i < 10; ++i) {
            Frame();
        }
        EXPECT_EQ(_described, opened) << "the open list reads what was described, and looks nothing up";
    }

    TEST_F(TerminalTabsSlotTest, TheContextMenuOffersShowCallsAndRevertAndRunsTheCommands) {
        class Commands : public SubscriptionHolder {
        public:
            Commands() {
                Subscribe<EditorCommandEvent, &Commands::OnCommand>(this);
            }

            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(String(event.commandId.ToStringView()));
            }

            Vector<String> ids;
        } commands;
        const TerminalTabId id = AddShell();

        ASSERT_NO_FATAL_FAILURE(ClickTab(id, 1));
        ASSERT_NO_FATAL_FAILURE(Click("Show calls"));
        ASSERT_NO_FATAL_FAILURE(ClickTab(id, 1));
        ASSERT_NO_FATAL_FAILURE(Click("Revert"));

        EXPECT_EQ(commands.ids, (Vector<String>{"terminal.showCalls", "terminal.revertTab"}));
    }

}  // namespace BECore::Tests

#endif
