#include <BECore/TerminalViewText.h>
#include <Common/EngineEnvironment.h>
#include <Common/TestShell.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/AgentAttachment.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <Widgets/Terminal/TerminalSlots.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{640.0f, 400.0f};
        constexpr ImVec2 kBiggerWindowSize{900.0f, 600.0f};
        constexpr ImVec2 kInsideTheSlot{200.0f, 150.0f};
        constexpr ImVec2 kOutsideTheWindow{1000.0f, 800.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr uint32_t kScrollbackLines = 500;
        constexpr uint32_t kShortGraceMs = 300;
        constexpr StringView kSlotName = "terminalScreen";

        /// A program that turns the mouse on (presses, SGR) and shows what it reads, ESC as `E`
        constexpr StringView kShowsItsMouse = "stty raw -echo; printf '\\033[?1000h\\033[?1006h'; echo ready; esc=$(printf '\\033'); "
                                              "while :; do c=$(dd bs=1 count=1 2>/dev/null); if [ \"$c\" = \"$esc\" ]; then c=E; fi; printf %s \"$c\"; done";

    }  // namespace

    /// The slot in an ImGui context with no backend, over a session running a fake program: input is made as a backend makes it
    /// (`io.Add*Event`) and the frames are run until the program has answered
    class TerminalSlotsTest : public ::testing::Test {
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
            io.ConfigInputTrickleEventQueue = false;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _slots.Register(PanelSlots::GetInstance());
            if (TestShell().empty()) {
                GTEST_SKIP() << "no POSIX shell: install Git";
            }
        }

        void TearDown() override {
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        void Start(StringView script) {
            TerminalSessionOptions options;
            options.arguments = TestShellArguments(script);
            options.killGraceMs = kShortGraceMs;
            options.scrollbackLines = kScrollbackLines;
            _session.Start(std::move(options));
            ASSERT_EQ(_session.GetState().phase, TerminalSessionPhase::Running);
            Settle();
        }

        /// One frame of an editor window that the slot sits in, with a global hotkey on F6 asked before it like `DispatchEditorHotkeys` does
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _session.Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(_windowSize);
            constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar;
            if (ImGui::Begin("TerminalTest", nullptr, flags)) {
                if (ImGui::Shortcut(ImGuiKey_F6, ImGuiInputFlags_RouteGlobal)) {
                    ++_hotkeyPresses;
                }
                PanelSlotDraw* const slot = PanelSlots::GetInstance().Find(kSlotName);
                ASSERT_NE(slot, nullptr);
                if (_drawSlot) {
                    (*slot)();
                }
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        bool FramesUntilText(StringView needle) {
            return WaitUntil([&] {
                Frame();
                return RunsText(_session.GetView()).find(needle.data(), 0, needle.size()) != String::npos;
            });
        }

        void ClickTheSlot() {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(kInsideTheSlot.x, kInsideTheSlot.y);
            Settle();
            io.AddMouseButtonEvent(0, true);
            Settle();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        void ClickOutside() {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(kOutsideTheWindow.x, kOutsideTheWindow.y);
            io.AddMouseButtonEvent(0, true);
            Settle();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        void PressKey(ImGuiKey key) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            Frame();
            io.AddKeyEvent(key, false);
            Frame();
        }

        TerminalSession _session;
        TerminalSlots _slots{&_session};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImVec2 _windowSize = kWindowSize;
        int _hotkeyPresses = 0;
        bool _drawSlot = true;
    };

    TEST_F(TerminalSlotsTest, TextAndEnterReachTheProgramOnlyWhileTheSlotHasTheFocus) {
        Start("read line; echo got:$line");

        ImGui::GetIO().AddInputCharactersUTF8("zz");
        PressKey(ImGuiKey_Enter);
        ClickTheSlot();
        ImGui::GetIO().AddInputCharactersUTF8("ok");
        Frame();
        PressKey(ImGuiKey_Enter);

        EXPECT_TRUE(FramesUntilText("got:ok"));
    }

    TEST_F(TerminalSlotsTest, ClickingElsewhereTakesTheKeyboardBack) {
        Start("read line; echo got:$line");
        ClickTheSlot();
        Frame();
        EXPECT_TRUE(ImGui::GetIO().WantCaptureKeyboard);
        EXPECT_TRUE(ImGui::GetIO().WantTextInput);

        ClickOutside();
        EXPECT_FALSE(ImGui::GetIO().WantCaptureKeyboard);
        EXPECT_FALSE(ImGui::GetIO().WantTextInput);
    }

    TEST_F(TerminalSlotsTest, CtrlCIsTheInterruptByteAndNotACopy) {
        Start("trap 'echo got-int' INT; echo ready; while :; do sleep 0.05; done");
        ASSERT_TRUE(FramesUntilText("ready"));
        ClickTheSlot();

        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);  // the physical Control key, whatever the platform swaps it to inside ImGui
        PressKey(ImGuiKey_C);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);

        EXPECT_TRUE(FramesUntilText("got-int"));
    }

    TEST_F(TerminalSlotsTest, ArrowKeysAndAltAreSentAsEscapeSequences) {
        Start("stty raw -echo; dd bs=1 count=5 2>/dev/null | od -An -c");
        ClickTheSlot();

        ImGuiIO& io = ImGui::GetIO();
        PressKey(ImGuiKey_UpArrow);
        io.AddKeyEvent(ImGuiMod_Alt, true);
        PressKey(ImGuiKey_B);
        io.AddKeyEvent(ImGuiMod_Alt, false);

        // od prints the bytes as the runs of a row: Up is ESC [ A, Alt + b is ESC b
        EXPECT_TRUE(FramesUntilText("033 [ A 033 b"));
    }

#if defined(SDL_PLATFORM_WINDOWS)
    // Elsewhere Ctrl + Alt is a chord whatever was typed with it: AltGr is a key of its own there
    TEST_F(TerminalSlotsTest, AltGrTypesItsCharacterAndSendsNoStroke) {
        Start("read line; echo \"got:[$line]\"");
        ClickTheSlot();

        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiMod_Alt, true);
        io.AddKeyEvent(ImGuiKey_Q, true);
        io.AddInputCharactersUTF8("@");
        Frame();
        io.AddKeyEvent(ImGuiKey_Q, false);
        io.AddKeyEvent(ImGuiMod_Alt, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        Settle();
        PressKey(ImGuiKey_Enter);

        EXPECT_TRUE(FramesUntilText("got:[@]"));
    }
#endif

    TEST_F(TerminalSlotsTest, ATypedKeyDoesNotRunAHotkeyWhileTheSlotIsFocusedButDoesElsewhere) {
        Start("while :; do sleep 0.05; done");
        PressKey(ImGuiKey_F6);
        EXPECT_GE(_hotkeyPresses, 1);

        _hotkeyPresses = 0;
        ClickTheSlot();
        PressKey(ImGuiKey_F6);
        PressKey(ImGuiKey_F6);
        EXPECT_EQ(_hotkeyPresses, 0);

        ClickOutside();
        PressKey(ImGuiKey_F6);
        EXPECT_GE(_hotkeyPresses, 1);
    }

    TEST_F(TerminalSlotsTest, TheWheelScrollsTheScrollbackOverTheSlot) {
        Start("i=0; while [ $i -lt 100 ]; do echo line$i; i=$((i+1)); done; while :; do sleep 0.05; done");
        ASSERT_TRUE(FramesUntilText("line99"));

        ImGui::GetIO().AddMousePosEvent(kInsideTheSlot.x, kInsideTheSlot.y);
        Settle();
        ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
        Settle();
        EXPECT_GT(_session.GetView().GetScrollOffset(), 0U);

        ImGui::GetIO().AddMouseWheelEvent(0.0f, -100.0f);
        Settle();
        EXPECT_EQ(_session.GetView().GetScrollOffset(), 0U);
    }

    TEST_F(TerminalSlotsTest, TheWheelAndAClickReachAProgramThatAskedForTheMouse) {
        Start(kShowsItsMouse);
        ASSERT_TRUE(FramesUntilText("ready"));
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(kInsideTheSlot.x, kInsideTheSlot.y);
        Settle();

        io.AddMouseWheelEvent(0.0f, 1.0f);
        Settle();
        EXPECT_TRUE(FramesUntilText("E[<64;"));

        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        Settle();
        EXPECT_TRUE(FramesUntilText("E[<2;"));

        // Released past the bottom right corner of the slot: the report is for the last cell
        io.AddMousePosEvent(kOutsideTheWindow.x, kOutsideTheWindow.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        Settle();
        const TerminalScreen* const screen = _session.GetScreen();
        const String release = Format("E[<2;{};{}m", screen->GetCols(), screen->GetRows());
        EXPECT_TRUE(FramesUntilText(StringView(release)));
    }

    TEST_F(TerminalSlotsTest, AButtonReleasedWhileTheSlotWasNotDrawnIsStillReleased) {
        Start(kShowsItsMouse);
        ASSERT_TRUE(FramesUntilText("ready"));
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(kInsideTheSlot.x, kInsideTheSlot.y);
        Settle();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Settle();

        _drawSlot = false;
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Settle();
        _drawSlot = true;

        EXPECT_TRUE(FramesUntilText("m"));
    }

    TEST_F(TerminalSlotsTest, ScrolledBackTheWheelStaysWithTheScrollback) {
        Start("printf '\\033[?1000h'; i=0; while [ $i -lt 100 ]; do echo line$i; i=$((i+1)); done; while :; do sleep 0.05; done");
        ASSERT_TRUE(FramesUntilText("line99"));
        ImGui::GetIO().AddMousePosEvent(kInsideTheSlot.x, kInsideTheSlot.y);
        Settle();

        ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
        Settle();
        EXPECT_EQ(_session.GetView().GetScrollOffset(), 0U) << "the wheel is the program's";

        _session.Scroll(9);
        Settle();
        ImGui::GetIO().AddMouseWheelEvent(0.0f, 1.0f);
        Settle();
        EXPECT_EQ(_session.GetView().GetScrollOffset(), 12U);
    }

    TEST_F(TerminalSlotsTest, AfterATerminalResetTheWheelScrollsAgain) {
        Start("printf '\\033[?1000h\\033c'; i=0; while [ $i -lt 100 ]; do echo line$i; i=$((i+1)); done; while :; do sleep 0.05; done");
        ASSERT_TRUE(FramesUntilText("line99"));
        ImGui::GetIO().AddMousePosEvent(kInsideTheSlot.x, kInsideTheSlot.y);
        Settle();

        ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
        Settle();
        EXPECT_GT(_session.GetView().GetScrollOffset(), 0U);
    }

    TEST_F(TerminalSlotsTest, WithNoSessionTheSlotDrawsNothingAndTakesNoKeys) {
        Start("read line; echo got:$line");
        _slots.SetSession(nullptr);

        ClickTheSlot();
        ImGui::GetIO().AddInputCharactersUTF8("ab");
        PressKey(ImGuiKey_Enter);
        EXPECT_FALSE(ImGui::GetIO().WantCaptureKeyboard);
        EXPECT_FALSE(ImGui::GetIO().WantTextInput);

        _slots.SetSession(&_session);
        ClickTheSlot();
        ImGui::GetIO().AddInputCharactersUTF8("ok");
        Frame();
        PressKey(ImGuiKey_Enter);
        EXPECT_TRUE(FramesUntilText("got:ok")) << "what was typed while no session was shown must not reach the program";
    }

    TEST_F(TerminalSlotsTest, TheKeysGoToTheSessionTheSlotWasLastGiven) {
        Start("read line; echo got:$line");
        TerminalSession other;
        TerminalSessionOptions options;
        options.arguments = TestShellArguments("read line; echo other:$line");
        options.killGraceMs = kShortGraceMs;
        other.Start(std::move(options));
        ASSERT_EQ(other.GetState().phase, TerminalSessionPhase::Running);

        _slots.SetSession(&other);
        ClickTheSlot();
        ImGui::GetIO().AddInputCharactersUTF8("x");
        Frame();
        PressKey(ImGuiKey_Enter);

        EXPECT_TRUE(WaitUntil([&] {
            Frame();
            other.Update();
            return RunsText(other.GetView()).find("other:x") != String::npos;
        }));
        EXPECT_EQ(RunsText(_session.GetView()).find("got:"), String::npos);
    }

    TEST_F(TerminalSlotsTest, TheAttachmentIsPastedRightBeforeTheEnterOfATypedMessage) {
        AgentAttachment attachment;
        attachment.ChooseNode("Canvas/Button");
        _slots.SetAttachment(&attachment);
        Start("read first; echo \"one=[$first]\"; read second; echo \"two=[$second]\"");
        ClickTheSlot();

        PressKey(ImGuiKey_Enter);
        EXPECT_TRUE(FramesUntilText("one=[]")) << "a lone Enter sends nothing extra";

        ImGui::GetIO().AddInputCharactersUTF8("ok");
        Frame();
        PressKey(ImGuiKey_Enter);
        EXPECT_TRUE(FramesUntilText("two=[ok Canvas/Button]"));
    }

    TEST_F(TerminalSlotsTest, TheGridFollowsTheRegionOfTheSlot) {
        Start("while :; do sleep 0.05; done");
        const TerminalScreen* const screen = _session.GetScreen();
        ASSERT_NE(screen, nullptr);
        const uint16_t cols = screen->GetCols();
        const uint16_t rows = screen->GetRows();

        _windowSize = kBiggerWindowSize;
        Settle();
        EXPECT_GT(screen->GetCols(), cols);
        EXPECT_GT(screen->GetRows(), rows);

        _windowSize = kWindowSize;
        Settle();
        EXPECT_EQ(screen->GetCols(), cols);
        EXPECT_EQ(screen->GetRows(), rows);
    }

}  // namespace BECore::Tests
