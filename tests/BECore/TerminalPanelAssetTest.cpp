#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/Terminal/TerminalPanelModel.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{900.0f, 500.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr StringView kUrl = "http://127.0.0.1:1234/mcp";
        constexpr StringView kToken = "secret-token";
        constexpr StringView kRestart = "Restart";

        Path TerminalPanelFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "TerminalPanel.xml";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        String ScreenText(const TerminalView& view) {
            String text;
            for (uint16_t row = 0; row < view.GetRowCount(); ++row) {
                const TerminalRowView line = view.GetRow(row);
                for (const TerminalRun& run : line.runs) {
                    text.append(line.text.data() + run.textOffset, run.textBytes);
                    text.push_back(' ');
                }
            }
            return text;
        }

        Vector<String> Script(StringView script) {
            return {"/bin/sh", "-c", String(script)};
        }

    }  // namespace

    /// The shipped `TerminalPanel.xml` drawn over `TerminalPanelModel` and its slot in an ImGui context with no backend, over a fake program in
    /// place of the shell and an injected source in place of the editor's MCP server
    class TerminalPanelAssetTest : public ::testing::Test {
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

            const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
            const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
            PanelValidationContext context;
            context.isKnownCommand = knownCommand;
            context.isKnownModel = knownModel;
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(TerminalPanelFile()), context);
            ASSERT_TRUE(loaded.asset);
            ASSERT_TRUE(loaded.issues.empty());
            _asset = loaded.asset;
            _windowName = Format("{}###{}", _asset->title, _asset->id);
            _interpreter.Prepare(_asset);
            _model = New<TerminalPanelModel>();
        }

        void TearDown() override {
            _handle.Reset();
            _model = {};
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        /// Opens the panel the way the widget does: the model is initialized, its source is registered, and it is told it is open
        void Open(StringView script, bool mcpOn) {
            _model->SetProgram(Script(script));
            _model->SetEnvironmentSource([this, mcpOn]() -> Optional<AgentChatTerminalEnvironment> {
                ++_environmentAsked;
                if (!mcpOn) {
                    return std::nullopt;
                }
                return AgentChatTerminalEnvironment{String(kUrl), String(kToken)};
            });
            _model->Initialize();
            TerminalPanelModel* model = _model.Get();
            _handle = _sources.Register("terminal", [model] { return model->GetObject(); });
            _model->OnOpenChanged(true);
            Settle();
        }

        const TerminalPanelView& View() const {
            return _model->GetView();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _model->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            if (ImGui::Begin(_windowName.c_str())) {
                _interpreter.Draw(_sources, _result, nullptr);
            }
            ImGui::End();
            ImGui::Render();
            if (_result.clicked) {
                EXPECT_TRUE(_model->RunCommand(_result.command, _result.argument)) << _result.command.c_str();
            }
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        bool FramesUntil(FunctionRef<bool()> done) {
            return WaitUntil([&] {
                Frame();
                return done();
            });
        }

        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && Contains(item.label, part)) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        IntrusivePtr<TerminalPanelModel> _model;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<PanelAsset> _asset;
        String _windowName;
        PanelDataSources _sources;
        PanelSourceHandle _handle;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        int _environmentAsked = 0;
    };

    TEST_F(TerminalPanelAssetTest, TheAssetIsTheHiddenTerminalWindowThatTheViewTerminalCommandOpens) {
        EXPECT_EQ(_asset->id, "Terminal");
        EXPECT_EQ(_asset->command, "view.terminal");
        EXPECT_FALSE(_asset->open);
        EXPECT_EQ(_windowName, "Terminal###Terminal");
    }

    TEST_F(TerminalPanelAssetTest, TheShellGetsTheTermAndTheMcpAddressAndTokenAndTheSlotTakesTheFocus) {
        ASSERT_NO_FATAL_FAILURE(Open("printf '<%s|%s|%s>\\n' \"$TERM\" \"$BAGI_MCP_URL\" \"$BAGI_MCP_TOKEN\"; exec cat", true));
        ASSERT_EQ(_model->GetSession().GetState().phase, TerminalSessionPhase::Running);

        const String expected = Format("<xterm-256color|{}|{}>", kUrl, kToken);
        EXPECT_TRUE(FramesUntil([&] { return Contains(ScreenText(_model->GetSession().GetView()), expected); })) << ScreenText(_model->GetSession().GetView()).c_str();
        EXPECT_FALSE(View().mcpOff);
        EXPECT_EQ(Find(kRestart), nullptr) << "a running shell with MCP has nothing to restart";

        const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
        ASSERT_NE(focused, nullptr);
        EXPECT_TRUE(Contains(focused->Name, "##terminal")) << "a panel that was just opened takes the keyboard without a click";
    }

    TEST_F(TerminalPanelAssetTest, WithTheMcpServerOffTheShellStillStartsAndThePanelSaysSoAndOffersARestart) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));

        EXPECT_EQ(_model->GetSession().GetState().phase, TerminalSessionPhase::Running);
        EXPECT_TRUE(View().mcpOff);
        EXPECT_NE(Find(kRestart), nullptr) << "the shell has no MCP variables: a restart gives them once the server is on";
    }

    TEST_F(TerminalPanelAssetTest, WhenTheProgramExitsTheRestartButtonAppearsAndStartsItAgain) {
        ASSERT_NO_FATAL_FAILURE(Open("exit 3", true));
        ASSERT_TRUE(FramesUntil([&] { return _model->GetSession().GetState().phase == TerminalSessionPhase::Exited; }));
        Settle();

        EXPECT_TRUE(View().canRestart);
        EXPECT_NE(View().statusText.find("code 3"), String::npos) << View().statusText.c_str();
        ASSERT_NE(Find(kRestart), nullptr);
        EXPECT_EQ(_environmentAsked, 1);

        ASSERT_NO_FATAL_FAILURE(Click(kRestart));
        EXPECT_EQ(_environmentAsked, 2) << "a restart asks for a token of its own";
        EXPECT_TRUE(FramesUntil([&] { return _model->GetSession().GetState().phase == TerminalSessionPhase::Exited; }));
    }

}  // namespace BECore::Tests

#endif
