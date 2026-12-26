#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/CommandPalette.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/Find/FindJump.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize(1280.0f, 720.0f);
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;

        constexpr StringView kScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Zed Main"><nodes><node name="Board"><children><node name="Zed Gem"/></children></node></nodes></scene>
</scenes></SceneManager>)";

        /// What the jumps send
        class JumpRecorder : public SubscriptionHolder {
        public:
            JumpRecorder() {
                Subscribe<AssetRevealRequestEvent, &JumpRecorder::OnReveal>(this);
                Subscribe<SelectSceneNodeRequestEvent, &JumpRecorder::OnSelect>(this);
                Subscribe<EditorCommandEvent, &JumpRecorder::OnCommand>(this);
                Subscribe<EditorToastEvent, &JumpRecorder::OnToast>(this);
            }

            Vector<PoolString> revealed;
            Vector<const SceneNode*> selected;
            Vector<String> commands;  // "id" or "id argument"
            Vector<String> toasts;

        private:
            void OnReveal(const AssetRevealRequestEvent& event) {
                revealed.push_back(event.path);
            }

            void OnSelect(const SelectSceneNodeRequestEvent& event) {
                selected.push_back(event.node);
            }

            void OnCommand(const EditorCommandEvent& event) {
                String text(event.commandId.ToStringView());
                if (!event.argument.empty()) {
                    text.push_back(' ');
                    text.append(event.argument.begin(), event.argument.end());
                }
                commands.push_back(std::move(text));
            }

            void OnToast(const EditorToastEvent& event) {
                toasts.push_back(event.text);
            }
        };

        class CommandPaletteTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _dir = TestTempDirectory("commandpalette");
                MakeEmptyDirectory(_dir);
                WriteFile(_dir / "assets/zed.png", "x");
                _fileSystem.AddContentRoot(_dir);
                _fileSystem.Initialize();
                _backend = New<FakeFileWatchBackend>();
                _watcher.Start(_backend);
                _palette.GetModel().SetFileSystem(_fileSystem);
                _palette.GetModel().SetWatcher(_watcher);

                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(deserializer);
                _scenes->Initialize();
                _scenes->SetActiveScene("Zed Main"_intern);
                EngineEnvironment::UseSceneManager(_scenes);

                PanelListRow panel;
                panel.id = "SceneEditor"_intern;
                panel.title = String("Zed Panel");
                _panels.push_back(std::move(panel));

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.ConfigMacOSXBehaviors = false;  // ImGuiMod_Ctrl of a key event stays Ctrl on every platform
                _index.Arm(*ImGui::GetCurrentContext());
            }

            void TearDown() override {
                SetActiveEditorLayout(EditorLayoutKind::Desktop);
                ImGui::DestroyContext();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                RemoveDirectory(_dir);
            }

            [[nodiscard]] FindSources Sources() {
                FindSources sources;
                sources.panels = {_panels.data(), _panels.size()};
                sources.commands = GetEditorCommands();
                sources.hotkeys = &_hotkeys;
                sources.scenes = _scenes.Get();
                return sources;
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                const Optional<FindKey> chosen = _palette.Draw([this] { return Sources(); }, 0, _field);
                if (chosen) {
                    _chosen.push_back(*chosen);
                    JumpToFound(*chosen, [this](PoolString panel) { _shown.push_back(panel); });
                }
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            void Press(ImGuiKey key) {
                ImGui::GetIO().AddKeyEvent(key, true);
                Settle();
                ImGui::GetIO().AddKeyEvent(key, false);
                Settle();
            }

            void OpenWith(const char* query) {
                _palette.Open();
                Settle();
                ImGui::GetIO().AddInputCharactersUTF8(query);
                Settle();
            }

            [[nodiscard]] bool IsOpen() const {
                return !ImGui::GetCurrentContext()->OpenPopupStack.empty();
            }

            [[nodiscard]] bool IsListed(StringView title) const {
                return eastl::any_of(_index.Items().begin(), _index.Items().end(), [title](const ImGuiItemRecord& item) { return item.visible && StringView(item.label) == title; });
            }

            [[nodiscard]] const SceneNode& Gem() const {
                return *_scenes->GetActiveScene()->GetRootNode().GetChildren().front()->GetChildren().front();
            }

            Path _dir;
            FileSystem _fileSystem;
            IntrusivePtr<FakeFileWatchBackend> _backend;
            FileWatcher _watcher{_fileSystem};
            IntrusivePtr<SceneManager> _scenes;
            Vector<PanelListRow> _panels;
            HotkeyMap _hotkeys;
            Optional<FindFieldRect> _field;
            ImGuiItemIndex _index;
            JumpRecorder _sent;
            Vector<FindKey> _chosen;
            Vector<PoolString> _shown;
            CommandPalette _palette;
        };

    }  // namespace

    TEST_F(CommandPaletteTest, ARowOfEveryKindIsAnItemLabelledWithItsTitle) {
        OpenWith("zed");

        for (const StringView title : {"Zed Panel", "Zed Main", "Zed Gem", "zed.png"}) {
            EXPECT_TRUE(IsListed(title)) << String(title).c_str();
        }
        Press(ImGuiKey_Escape);
        Press(ImGuiKey_Escape);
        OpenWith("save scene");
        EXPECT_TRUE(IsListed("Save Scene"));
    }

    TEST_F(CommandPaletteTest, EnterOnAFileAsksTheFilesPanelToRevealItAndClosesTheList) {
        OpenWith("zed.png");
        Press(ImGuiKey_Enter);

        ASSERT_EQ(_sent.revealed.size(), 1u);
        EXPECT_EQ(_sent.revealed[0].ToStringView(), "assets/zed.png");
        EXPECT_FALSE(IsOpen());
    }

    TEST_F(CommandPaletteTest, EnterOnANodeAsksForItsSelection) {
        OpenWith("zed gem");
        Press(ImGuiKey_Enter);

        ASSERT_EQ(_sent.selected.size(), 1u);
        EXPECT_EQ(_sent.selected[0], &Gem());
    }

    TEST_F(CommandPaletteTest, ANodeThatIsGoneWhenItIsChosenIsOneToast) {
        OpenWith("zed gem");
        SceneNode& board = *_scenes->GetActiveScene()->GetRootNode().GetChildren().front();
        board.RemoveChild(board.GetChildren().front().Get());
        Press(ImGuiKey_Enter);

        EXPECT_TRUE(_sent.selected.empty());
        ASSERT_EQ(_sent.toasts.size(), 1u);
        EXPECT_NE(_sent.toasts[0].find("Zed Gem"), String::npos);
    }

    TEST_F(CommandPaletteTest, APanelIsShownByTheLayoutAndOpenedAsAPageInAPagedOne) {
        OpenWith("zed panel");
        Press(ImGuiKey_Enter);
        ASSERT_EQ(_shown.size(), 1u);
        EXPECT_EQ(_shown[0], "SceneEditor"_intern);

        SetActiveEditorLayout(EditorLayoutKind::Phone);
        OpenWith("zed panel");
        Press(ImGuiKey_Enter);
        EXPECT_EQ(_shown.size(), 1u);
        ASSERT_EQ(_sent.commands.size(), 1u);
        EXPECT_EQ(_sent.commands[0], "phone.open SceneEditor");
    }

    TEST_F(CommandPaletteTest, ARowThatEndsTheSessionIsNotRunByAPlainEnter) {
        OpenWith("quit");
        ASSERT_FALSE(_palette.GetModel().GetRows().empty());
        ASSERT_TRUE(_palette.GetModel().GetRows()[0].ending);

        Press(ImGuiKey_Enter);
        EXPECT_TRUE(_chosen.empty());
        EXPECT_TRUE(IsOpen());

        Press(ImGuiKey_DownArrow);
        Press(ImGuiKey_Enter);
        ASSERT_EQ(_chosen.size(), 1u);
        ASSERT_EQ(_sent.commands.size(), 1u);
        EXPECT_EQ(_sent.commands[0], "file.quit");
    }

    TEST_F(CommandPaletteTest, AChosenRowIsTheFirstOneOfTheNextEmptyQuery) {
        OpenWith("zed.png");
        Press(ImGuiKey_Enter);
        _palette.Open();
        Settle();

        ASSERT_FALSE(_palette.GetModel().GetRows().empty());
        EXPECT_EQ(_palette.GetModel().GetRows()[0].title, "zed.png");
    }

    TEST_F(CommandPaletteTest, TheRowThePersonMovedToStaysSelectedWhenTheFilesAreListedAgain) {
        OpenWith("zed");
        Press(ImGuiKey_DownArrow);
        const FindKey second = _palette.GetModel().GetRows()[1].key;
        // A file that goes before the others of its kind moves no row above the second one
        WriteFile(_dir / "assets/zzz_zed.png", "x");
        AssetMovedEvent::Emit();
        Settle();
        Press(ImGuiKey_Enter);

        ASSERT_EQ(_chosen.size(), 1u);
        EXPECT_EQ(_chosen[0], second);
    }

    TEST_F(CommandPaletteTest, TheListOpensOverTheFieldAndWithoutOneInTheMiddle) {
        _field = FindFieldRect{ImVec2(100.0f, 4.0f), 600.0f};
        _palette.Open();
        Settle();
        ASSERT_TRUE(IsOpen());
        const ImGuiWindow* window = ImGui::GetCurrentContext()->OpenPopupStack[0].Window;
        ASSERT_NE(window, nullptr);
        EXPECT_NEAR(window->Pos.x + window->Size.x * 0.5f, 400.0f, 1.0f);
        EXPECT_NEAR(window->Pos.y, 4.0f, 1.0f);

        ImGui::GetCurrentContext()->OpenPopupStack.clear();
        _field.reset();
        _palette.Open();
        Settle();
        window = ImGui::GetCurrentContext()->OpenPopupStack[0].Window;
        EXPECT_NEAR(window->Pos.x + window->Size.x * 0.5f, kDisplaySize.x * 0.5f, 1.0f);
    }

    namespace {

        class SearchChordTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.ConfigMacOSXBehaviors = false;
            }

            void TearDown() override {
                ImGui::DestroyContext();
            }

            void Frames(const HotkeyMap& hotkeys) {
                for (int i = 0; i < kSettleFrames; ++i) {
                    ImGui::GetIO().DeltaTime = kFrameSeconds;
                    ImGui::NewFrame();
                    ImGui::Begin("Window");
                    DispatchEditorHotkeys(hotkeys);
                    ImGui::End();
                    ImGui::Render();
                }
            }

            void PressCtrlK(const HotkeyMap& hotkeys) {
                Frames(hotkeys);  // ImGui routes a chord to a caller that asked for it in an earlier frame
                for (const bool down : {true, false}) {
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down);
                    ImGui::GetIO().AddKeyEvent(ImGuiKey_K, down);
                    Frames(hotkeys);
                }
            }

            JumpRecorder _sent;
        };

        constexpr KeyChord kCtrlK{ImGuiKey_K, kChordModCtrl};

    }  // namespace

    TEST_F(SearchChordTest, CtrlKOpensTheSearchAlsoWhenItsOwnChordWasTakenAway) {
        HotkeyMap hotkeys;
        PressCtrlK(hotkeys);
        ASSERT_TRUE(hotkeys.Unbind(EditorCommandIds::kViewCommandPalette));
        PressCtrlK(hotkeys);

        ASSERT_EQ(_sent.commands.size(), 2u);
        EXPECT_EQ(_sent.commands[0], "view.commandPalette");
        EXPECT_EQ(_sent.commands[1], "view.commandPalette");
    }

    TEST_F(SearchChordTest, ACtrlKTheUserGaveToAnotherCommandRunsThatOneAlone) {
        HotkeyMap hotkeys;
        ASSERT_EQ(hotkeys.Assign(EditorCommandIds::kSceneSave, kCtrlK).status, AssignStatus::Assigned);
        PressCtrlK(hotkeys);

        ASSERT_EQ(_sent.commands.size(), 1u);
        EXPECT_EQ(_sent.commands[0], "scene.save");
    }

}  // namespace BECore::Tests
