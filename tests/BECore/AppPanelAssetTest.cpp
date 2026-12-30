#include <BECore/AppControlTest.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/AppPanel/AppPanelAssetModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{420.0f, 560.0f};
        constexpr float kSameRowTolerance = 2.0f;

        Path AppPanelFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "AppPanel.xml";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    /// The shipped `AppPanel.xml` drawn over the two models of the App panel in an ImGui context with no backend, found and driven the way a control
    /// client does it: by the labels of `ImGuiItemIndex`, with the mouse and the keyboard of ImGui
    class AppPanelAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            StartImGui({.displaySize = kDisplaySize});

            const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
            const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
            PanelValidationContext context;
            context.isKnownCommand = knownCommand;
            context.isKnownModel = knownModel;
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(AppPanelFile()), context);
            ASSERT_TRUE(loaded.asset);
            ASSERT_TRUE(loaded.issues.empty());
            _asset = loaded.asset;
            _windowName = Format("{}###{}", _asset->title, _asset->id);
            _interpreter.Prepare(_asset);

            _panelHandle = _sources.Register("panel", [this] { return _panel.GetObject(); });
            _gameHandle = _sources.Register("app", [this] { return _active.GetObject(); });
            SetApp(&_game);
        }

        void TearDown() override {
            _panelHandle.Reset();
            _gameHandle.Reset();
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            StopImGui();
        }

        void SetApp(IApp* game) {
            _panel.SetApp(game);
            _active.SetApp(game);
            Settle();
        }

        /// The frame of the widget: the models update, the window is drawn, and a click is run as a command after that
        void OnDraw() override {
            _panel.Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            if (ImGui::Begin(_windowName.c_str())) {
                _interpreter.Draw(_sources, _result, nullptr);
            }
            ImGui::End();
            if (_result.clicked) {
                EXPECT_TRUE(_panel.RunCommand(_result.command, _result.argument)) << _result.command.c_str();
            }
        }

        IntrusivePtr<PanelAsset> _asset;
        String _windowName;
        PanelDataSources _sources;
        PanelSourceHandle _panelHandle;
        PanelSourceHandle _gameHandle;
        AppPanelAssetModel _panel;
        ActiveAppSourceModel _active;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        FakeControllableGame _game;
    };

    TEST_F(AppPanelAssetTest, TheAssetIsTheHiddenWindowThatTheViewGameCommandOpens) {
        EXPECT_EQ(_asset->id, "AppPanel");
        EXPECT_EQ(_asset->title, "App");
        EXPECT_EQ(_asset->command, "view.app");
        EXPECT_FALSE(_asset->open);
        EXPECT_EQ(_windowName, "App###AppPanel");
    }

    TEST_F(AppPanelAssetTest, TheControlsHaveTheLabelsAClientFindsThemBy) {
        ASSERT_TRUE(Shows("##appActionFilter"));
        ASSERT_TRUE(Shows("inc"));
        ASSERT_TRUE(Shows("Reset"));
        EXPECT_TRUE(Shows("AddToCounter(amount)##call"));
        EXPECT_TRUE(Shows("Fields"));
        EXPECT_TRUE(Shows("State"));
    }

    TEST_F(AppPanelAssetTest, ATextTypedIntoTheFilterNarrowsTheActions) {
        ASSERT_NO_FATAL_FAILURE(Click("##appActionFilter"));
        Type("zzz");

        EXPECT_FALSE(Shows("inc##perform"));
        EXPECT_TRUE(_panel.GetView().noActionMatches);
        EXPECT_EQ(_panel.GetView().filter, "zzz");
    }

    TEST_F(AppPanelAssetTest, AClickOnAnActionReachesTheGame) {
        ASSERT_NO_FATAL_FAILURE(Click("inc##perform"));

        EXPECT_EQ(_game.counter, 1);
        EXPECT_TRUE(_panel.GetView().resultOk);
        EXPECT_EQ(_panel.GetView().lastResult, "{\"counter\":1}");
    }

    TEST_F(AppPanelAssetTest, AClickOnResetStartsTheGameOver) {
        _game.counter = 4;
        ++_game.version;
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("Reset"));

        EXPECT_EQ(_game.counter, 0);
    }

    TEST_F(AppPanelAssetTest, AMethodRunsWithTheArgumentsTypedInItsOwnRow) {
        const ImGuiItemRecord* button = Find("AddToCounter(amount)##call");
        ASSERT_NE(button, nullptr);
        const float rowY = button->CenterY();
        const ImGuiItemRecord* arguments = nullptr;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.visible && Contains(item.label, "##arguments") && std::abs(item.CenterY() - rowY) < kSameRowTolerance) {
                arguments = &item;
            }
        }
        ASSERT_NE(arguments, nullptr) << "the input of the row is not on the line of its button";
        ClickAt(ImVec2(arguments->CenterX(), arguments->CenterY()));
        Type("amount=3");

        ASSERT_NO_FATAL_FAILURE(Click("AddToCounter(amount)##call"));

        EXPECT_EQ(_game.counter, 3);
    }

    TEST_F(AppPanelAssetTest, TheStateStartsCollapsedAndCopyPutsItOnTheClipboard) {
        EXPECT_FALSE(Shows("Copy"));

        ASSERT_NO_FATAL_FAILURE(Click("State"));
        ASSERT_NO_FATAL_FAILURE(Click("Copy"));

        EXPECT_TRUE(Contains(ImGui::GetClipboardText(), "\"counter\": 0"));
    }

    TEST_F(AppPanelAssetTest, AGameThatIsNotControllableHasNoActionsOrState) {
        FakePlainGame plain;
        SetApp(&plain);

        EXPECT_FALSE(Shows("##appActionFilter"));
        EXPECT_FALSE(Shows("State"));
        EXPECT_TRUE(Shows("Reset"));
    }

    TEST_F(AppPanelAssetTest, WithNoGameTheWindowHoldsTheEmptyStateOnly) {
        SetApp(nullptr);

        EXPECT_NE(ImGui::FindWindowByName(_windowName.c_str()), nullptr);
        EXPECT_FALSE(Shows("Reset"));
        EXPECT_FALSE(Shows("##appActionFilter"));
        EXPECT_FALSE(Shows("Fields"));
    }

}  // namespace BECore::Tests
