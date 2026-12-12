// The shipped `ChatBarPanel.xml`, the bar of the Chat layout, hosted by a real `AssetPanelWidget` and drawn into a host window in an ImGui context with no backend.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/ChatBarModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kPhoneDisplay{360.0f, 640.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr StringView kAsset = "ChatBarPanel";
        // An icon button is named by its element's id, a button with a word by the word
        constexpr StringView kPlayButton = "##play";
        constexpr StringView kStopButton = "##stop";
        constexpr StringView kPauseButton = "##pause";
        constexpr StringView kPointButton = "Point";
        constexpr StringView kOpenEditorButton = "Open editor";

        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            [[nodiscard]] size_t Count(PoolString id) const {
                size_t count = 0;
                for (const PoolString seen : ids) {
                    count += seen == id ? 1 : 0;
                }
                return count;
            }

            Vector<PoolString> ids;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(event.commandId);
            }
        };

        class ModeToolbar final : public DefaultViewportToolbar {
        public:
            [[nodiscard]] ViewportInputMode GetInputMode() const override {
                return mode;
            }

            ViewportInputMode mode = ViewportInputMode::Play;
        };

    }  // namespace

    class ChatBarAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("chat_bar_config");
            _settingsDir = TestTempDirectory("chat_bar_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            const Path shipped = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ChatBarPanel.xml";
            WriteFile(_dir / "ChatBarPanel.xml", ReadFile(shipped));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kPhoneDisplay;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            // The sizes of the Chat layout on a phone's display
            ImGuiStyle& style = ImGui::GetStyle();
            ApplyImGuiTheme(style, 1.0f, ImGuiSizeProfile::Touch);
            style.FontScaleDpi = GetImGuiFontFactor(ImGuiSizeProfile::Touch);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kAsset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kAsset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            _hostHandle.Reset();
            _host.reset();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kPhoneDisplay);
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
            if (ImGui::Begin("##Host", nullptr, hostFlags)) {
                // As EditorLayoutWidget::DrawPagedBar draws it
                constexpr ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings;
                if (ImGui::BeginChild("##ChatBar", ImVec2(0.0f, MainToolbar::GetHeight()), ImGuiChildFlags_AlwaysUseWindowPadding, barFlags)) {
                    PanelBarsRegistry::Draw(kAsset);
                    _barScrollMax = ImGui::GetCurrentWindow()->ScrollMax;
                }
                ImGui::EndChild();
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            const ImVec2 center(item->CenterX(), item->CenterY());
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(center.x, center.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        Path _dir;
        Path _settingsDir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _hostHandle;
        ImVec2 _barScrollMax;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
        CommandRecorder _commands;
    };

    TEST_F(ChatBarAssetTest, PlayTurnsIntoStopAndBothRunThePlayCommand) {
        ASSERT_NO_FATAL_FAILURE(Click(kPlayButton));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kGamePlay), 1u);
        EXPECT_EQ(Find(kStopButton), nullptr);

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        EXPECT_EQ(Find(kPlayButton), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click(kStopButton));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kGamePlay), 2u);
    }

    TEST_F(ChatBarAssetTest, PauseAndPointNeedARunningGame) {
        ASSERT_NO_FATAL_FAILURE(Click(kPauseButton));
        ASSERT_NO_FATAL_FAILURE(Click(kPointButton));
        EXPECT_TRUE(_commands.ids.empty());

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPauseButton));
        ASSERT_NO_FATAL_FAILURE(Click(kPointButton));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kGamePause), 1u);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewportInputMode), 1u);
    }

    TEST_F(ChatBarAssetTest, OpenEditorRunsItsCommand) {
        ASSERT_NO_FATAL_FAILURE(Click(kOpenEditorButton));

        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewOpenEditor), 1u);
    }

    TEST_F(ChatBarAssetTest, AtTouchSizesOnA360UnitScreenEveryButtonIsOnItWithNoSidewaysScroll) {
        _host->playModel.Sync(false, false, 1.0);
        Settle();

        EXPECT_EQ(_barScrollMax.x, 0.0f);
        EXPECT_EQ(_barScrollMax.y, 0.0f);
        for (const StringView button : {kStopButton, kPauseButton, kPointButton, kOpenEditorButton}) {
            const ImGuiItemRecord* item = Find(button);
            ASSERT_NE(item, nullptr) << String(button).c_str();
            EXPECT_GE(item->minX, 0.0f) << String(button).c_str();
            EXPECT_LE(item->maxX, kPhoneDisplay.x) << String(button).c_str();
        }
    }

    TEST(ChatBarModelTest, PointingIsTheEditModeInEffectWhichEditedScenesForce) {
        EngineEnvironment::EnsureCoreServices();
        ModeToolbar toolbar;
        const ViewportToolbarHandle handle = ViewportToolbarRegistry::GetInstance().Register(toolbar);
        const IntrusivePtr<ChatBarModel> model = New<ChatBarModel>();
        const auto pointing = [&model] {
            model->Update();
            return static_cast<const ChatBarView*>(model->GetObject().ConstAddress())->pointing;
        };

        CoreManager::GetPlaySession().Reset();
        EXPECT_FALSE(pointing());
        toolbar.mode = ViewportInputMode::Edit;
        EXPECT_TRUE(pointing());

        toolbar.mode = ViewportInputMode::Play;
        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_TRUE(pointing());
        CoreManager::GetPlaySession().Reset();
    }

}  // namespace BECore::Tests
