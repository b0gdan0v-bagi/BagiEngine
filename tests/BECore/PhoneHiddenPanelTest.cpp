// The command of a panel a paged layout has no window for (AssetPanelWidget::OnCommand): an open flag nobody sees is refused with a toast.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        /// `{}` slots: the asset id (and the name of its file), the window kind, the command and the `open` attribute
        constexpr const char* kAsset = R"(<PanelAsset id="{}" title="{}" window="{}" command="{}" open="{}" width="300" height="200">
  <elements>
    <element type="PanelText" id="note" text="Hello"/>
  </elements>
</PanelAsset>)";

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            Vector<String> texts;

        private:
            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }
        };

    }  // namespace

    /// Real `AssetPanelWidget`s over asset files named like the engine's own (Export is a floating panel the table hides, Generate a docked one, File changes one it hides
    /// too, and Console one it shows), asked their commands the way the palette asks them
    class PhoneHiddenPanelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _layout = GetActiveEditorLayout();
            _dir = TestTempDirectory("phone_hidden_panel");
            MakeEmptyDirectory(_dir);
            WriteAsset("Export", "Floating", "view.export");
            WriteAsset("Generate", "Docked", "view.generate");
            WriteAsset("Console", "Docked", "view.console");
            WriteAsset("AgentChat", "Docked", "view.agentChat");
            WriteAsset("History", "Floating", "view.history");
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            ImGui::CreateContext();
        }

        void TearDown() override {
            _widgets.clear();
            ImGui::DestroyContext();
            SetActiveEditorLayout(_layout);
            RemoveDirectory(_dir);
        }

        void WriteAsset(StringView id, StringView window, StringView command) const {
            WriteFile(_dir / Format("{}Panel.xml", id).c_str(), Format(kAsset, id, id, window, command, "false").c_str());
        }

        /// The widget of the asset @p id, closed, that opens and closes on its command
        AssetPanelWidget& Make(StringView id) {
            const String name = Format("{}Panel", id);
            IntrusivePtr<AssetPanelWidget> widget = New<AssetPanelWidget>();
            widget->SetConfigManager(_manager);
            widget->SetAsset(name);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(name));
            EXPECT_TRUE(deserializer);
            EXPECT_TRUE(widget->Initialize(*deserializer));
            EXPECT_TRUE(widget->GetHolder().Issues().empty());
            _widgets.push_back(widget);
            return *_widgets.back();
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        EditorLayoutKind _layout = EditorLayoutKind::Desktop;
        Vector<IntrusivePtr<AssetPanelWidget>> _widgets;
        ToastRecorder _toasts;
    };

    TEST_F(PhoneHiddenPanelTest, InPhoneTheCommandOfAHiddenFloatingOrDockedPanelLeavesItClosedAndSaysSo) {
        AssetPanelWidget& exportPanel = Make("Export");
        AssetPanelWidget& generate = Make("Generate");
        SetActiveEditorLayout(EditorLayoutKind::Phone);

        EditorCommandEvent::Emit(EditorCommandIds::kViewExport);
        EditorCommandEvent::Emit(EditorCommandIds::kViewGenerate);

        EXPECT_FALSE(exportPanel.IsOpen());
        EXPECT_FALSE(generate.IsOpen());
        EXPECT_EQ(_toasts.texts, (Vector<String>{"Export is not available in the Phone layout", "Generate is not available in the Phone layout"}));
    }

    TEST_F(PhoneHiddenPanelTest, InPhoneTheCommandOfAPanelThatIsShownTogglesItAsBefore) {
        AssetPanelWidget& console = Make("Console");
        SetActiveEditorLayout(EditorLayoutKind::Phone);

        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        EXPECT_TRUE(console.IsOpen());
        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        EXPECT_FALSE(console.IsOpen());
        EXPECT_TRUE(_toasts.texts.empty());
    }

    TEST_F(PhoneHiddenPanelTest, InDesktopTheHiddenPanelsToggle) {
        AssetPanelWidget& exportPanel = Make("Export");
        SetActiveEditorLayout(EditorLayoutKind::Desktop);

        EditorCommandEvent::Emit(EditorCommandIds::kViewExport);
        EXPECT_TRUE(exportPanel.IsOpen());
        EditorCommandEvent::Emit(EditorCommandIds::kViewExport);
        EXPECT_FALSE(exportPanel.IsOpen());
        EXPECT_TRUE(_toasts.texts.empty());
    }

    TEST_F(PhoneHiddenPanelTest, InChatAnotherDockedPanelAndAPanelThePhoneHidesStayClosedAndSaySo) {
        AssetPanelWidget& console = Make("Console");
        AssetPanelWidget& exportPanel = Make("Export");
        SetActiveEditorLayout(EditorLayoutKind::Chat);

        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        EditorCommandEvent::Emit(EditorCommandIds::kViewExport);

        EXPECT_FALSE(console.IsOpen());
        EXPECT_FALSE(exportPanel.IsOpen());
        EXPECT_EQ(_toasts.texts, (Vector<String>{"Console is not available in the Chat layout; open the editor", "Export is not available in the Chat layout; open the editor"}));
    }

    TEST_F(PhoneHiddenPanelTest, InChatTheChatAndAShownFloatingPanelToggle) {
        AssetPanelWidget& chat = Make("AgentChat");
        AssetPanelWidget& history = Make("History");
        SetActiveEditorLayout(EditorLayoutKind::Chat);

        EditorCommandEvent::Emit(EditorCommandIds::kViewAgentChat);
        EditorCommandEvent::Emit(EditorCommandIds::kViewHistory);

        EXPECT_TRUE(chat.IsOpen());
        EXPECT_TRUE(history.IsOpen());
        EXPECT_TRUE(_toasts.texts.empty());
    }

    TEST_F(PhoneHiddenPanelTest, AHiddenPanelThatIsOpenIsClosedByItsCommandInPhone) {
        AssetPanelWidget& exportPanel = Make("Export");
        exportPanel.SetOpen(true);
        SetActiveEditorLayout(EditorLayoutKind::Phone);

        EditorCommandEvent::Emit(EditorCommandIds::kViewExport);

        EXPECT_FALSE(exportPanel.IsOpen());
        EXPECT_TRUE(_toasts.texts.empty());
    }

}  // namespace BECore::Tests
