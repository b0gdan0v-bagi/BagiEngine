#include <BECore/Config/ConfigManager.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr StringView kAsset = "PhoneBarPanel";
        constexpr const char* kHostName = "##Host";
        constexpr auto kViewport = "Viewport"_intern;
        constexpr auto kConsole = "Console"_intern;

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
            String lastArgument;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(event.commandId);
                lastArgument = event.argument;
            }
        };

        class FakePanel : public IEditorPanel {
        public:
            explicit FakePanel(bool open) : isOpen(open) {}

            [[nodiscard]] bool IsOpen() const override {
                return isOpen;
            }

            void SetOpen(bool open) override {
                isOpen = open;
            }

            bool isOpen;
        };

        Path ShippedFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "PhoneBarPanel.xml";
        }

    }  // namespace

    /// The shipped Phone bar hosted by a real `AssetPanelWidget` over its real models and a fake editor host, drawn through `PanelBarsRegistry` into a host window in an ImGui
    /// context with no backend; the buttons are found by the labels of `ImGuiItemIndex` and clicked with the mouse
    class PhoneBarAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("phone_bar_config");
            _settingsDir = TestTempDirectory("phone_bar_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            WriteFile(_dir / "PhoneBarPanel.xml", ReadFile(ShippedFile()));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            _viewportHandle = EditorPanelRegistry::GetInstance().Register(kViewport, _viewport);
            _consoleHandle = EditorPanelRegistry::GetInstance().Register(kConsole, _console);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            _consoleHandle.Reset();
            _viewportHandle.Reset();
            _hostHandle.Reset();
            _host.reset();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        void StartWidget() {
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kAsset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kAsset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            if (_widget) {
                _widget->Update();
            }
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kDisplaySize);
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
            if (ImGui::Begin(kHostName, nullptr, hostFlags)) {
                PanelBarsRegistry::Draw(kAsset);
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        const ImGuiItemRecord* Find(StringView id) {
            const String link = Format("##{}", id);
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(link) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The visible item whose label starts with @p text (a selectable's label carries its element id after the text)
        const ImGuiItemRecord* FindLabelled(StringView text) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).starts_with(text)) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView id) {
            const ImGuiItemRecord* item = Find(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            ClickItem(*item);
        }

        void ClickItem(const ImGuiItemRecord& record) {
            // The next frame rebuilds the index the record is in
            const ImVec2 center(record.CenterX(), record.CenterY());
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
        FakePanel _viewport{true};
        FakePanel _console{false};
        EditorPanelHandle _viewportHandle;
        EditorPanelHandle _consoleHandle;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
        CommandRecorder _commands;
    };

    TEST_F(PhoneBarAssetTest, PlayIsShownWhileStoppedAndStopWhileRunningAndBothRunThePlayCommand) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_NE(Find("play"), nullptr);
        EXPECT_EQ(Find("stop"), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click("play"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kGamePlay), 1u);

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        EXPECT_EQ(Find("play"), nullptr);
        EXPECT_NE(Find("stop"), nullptr);
    }

    TEST_F(PhoneBarAssetTest, PauseNeedsARunningGameAndThePaletteButtonRunsItsCommand) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(Click("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kGamePause), 0u);
        _host->playModel.Sync(false, false, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kGamePause), 1u);

        ASSERT_NO_FATAL_FAILURE(Click("palette"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewCommandPalette), 1u);
    }

    TEST_F(PhoneBarAssetTest, UndoAndRedoAreDisabledWhileTheUndoTargetHasNoStep) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(Click("undo"));
        ASSERT_NO_FATAL_FAILURE(Click("redo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditUndo), 0u);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditRedo), 0u);
    }

    TEST_F(PhoneBarAssetTest, ThePanelListNamesTheCurrentPageAndAPickOpensAClosedPanel) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_EQ(FindLabelled("Console"), nullptr) << "the list is closed";

        ASSERT_NO_FATAL_FAILURE(Click("pages"));
        const ImGuiItemRecord* console = FindLabelled("Console");
        ASSERT_NE(console, nullptr);
        ClickItem(*console);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPhoneOpen), 1u);
        EXPECT_EQ(StringView(_commands.lastArgument), "Console");
        EXPECT_TRUE(_console.isOpen);
        EXPECT_EQ(_host->phonePages.GetCurrent(), kConsole);
    }

    TEST_F(PhoneBarAssetTest, TheLayoutDropdownRunsTheLayoutCommands) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(Click("layout"));
        const ImGuiItemRecord* desktop = FindLabelled("Desktop");
        ASSERT_NE(desktop, nullptr);
        ClickItem(*desktop);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewLayoutDesktop), 1u);
    }

}  // namespace BECore::Tests
