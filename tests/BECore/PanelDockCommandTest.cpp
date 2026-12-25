#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr auto kNotes = "Notes"_intern;

        /// A panel of the catalogue as the widget's panels are, its window drawn while it is open
        class WindowedPanel : public IEditorPanel {
        public:
            WindowedPanel()
                : _handle(EditorPanelRegistry::GetInstance().Register(kNotes, *this)), _listed(PanelCatalog::GetInstance().Register({kNotes, "Notes", "Notes", {}, {}, PanelPlace::Bottom, 0, this})) {}

            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            void Draw() {
                if (open) {
                    ImGui::Begin("Notes", &open);
                    ImGui::End();
                }
            }

            bool open = false;

        private:
            EditorPanelHandle _handle;
            PanelCatalogHandle _listed;
        };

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
    class PanelDockCommandTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("PanelDockCommand");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            _defaultLayout = DefaultEditorLayout();
            EngineEnvironment::UseSceneManager(New<SceneManager>());
            Start();
        }

        void TearDown() override {
            Stop();
            EngineEnvironment::UseSceneManager({});
            SetActiveImGuiFonts({});
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            _variable.reset();
            RemoveDirectory(_directory);
        }

        void Start() {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _panel.emplace();
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            Settle();
        }

        void Stop() {
            _widget.Reset();
            _panel.reset();
            ImGui::DestroyContext();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                RenderEvents::ImGuiNewFrameEvent::Emit();
                ImGui::NewFrame();
                _widget->Update();
                _panel->Draw();
                ImGui::Render();
            }
        }

        void Run(PoolString command, StringView argument = "Notes") {
            EditorCommandEvent::Emit(command, String(argument));
            Settle();
        }

        /// What `panels.json` holds after the last Settle
        [[nodiscard]] PanelShellModel Stored() const {
            PanelShellModel model(_directory);
            EXPECT_TRUE(model.Load());
            const PanelCatalogEntry entry{kNotes, "Notes", "Notes", {}, {}, PanelPlace::Bottom, 0, nullptr};
            model.SetPanels({&entry, 1});
            return model;
        }

        Path _directory;
        Optional<ScopedEditorVariable> _variable;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        Optional<WindowedPanel> _panel;
        IntrusivePtr<EditorLayoutWidget> _widget;
        ToastCount _toasts;
    };

    TEST_F(PanelDockCommandTest, EachMoveOpensAClosedPanelAndKeepsItsPlaceOverARestart) {
        using namespace EditorCommandIds;
        const Pair<PoolString, PanelPlace> moves[] = {{kViewMovePanelLeft, PanelPlace::Left}, {kViewMovePanelWindow, PanelPlace::Window}, {kViewMovePanelBottom, PanelPlace::Bottom}};
        for (const auto& [command, place] : moves) {
            _panel->open = false;
            Settle();

            Run(command);

            EXPECT_TRUE(_panel->open) << command.CStr();
            EXPECT_EQ(Stored().GetPlace(kNotes), place) << command.CStr();
        }
        Run(kViewMovePanelLeft);

        Stop();
        Start();

        EXPECT_TRUE(_panel->open);
        EXPECT_EQ(Stored().GetPlace(kNotes), PanelPlace::Left);
        EXPECT_EQ(_toasts.warnings, 0);
    }

    TEST_F(PanelDockCommandTest, APinAndAnUnpinAreStoredAndLeaveTheOpenFlag) {
        using namespace EditorCommandIds;
        Run(kViewPinPanel);
        EXPECT_TRUE(Stored().IsPinned(kNotes));
        EXPECT_FALSE(_panel->open);

        _panel->open = true;
        Run(kViewUnpinPanel);
        EXPECT_FALSE(Stored().IsPinned(kNotes));
        EXPECT_TRUE(_panel->open);
    }

    TEST_F(PanelDockCommandTest, AnIdWithNoPlaceIsOneToastAndOneWarningAndChangesNothing) {
        const LogRecorder log;

        Run(EditorCommandIds::kViewMovePanelLeft, "Viewport");
        Run(EditorCommandIds::kViewPinPanel, "NoSuchPanelOfThisTest");
        LogEvent::Flush();

        EXPECT_EQ(_toasts.warnings, 2);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no panel that can be moved or pinned"}), 2u);
        EXPECT_FALSE(_panel->open);
    }

    TEST_F(PanelDockCommandTest, APagedLayoutTakesNoMoveAndNoPin) {
        Run(EditorCommandIds::kViewLayoutPhone, "");
        const int before = _toasts.warnings;

        Run(EditorCommandIds::kViewMovePanelLeft);
        Run(EditorCommandIds::kViewPinPanel);

        EXPECT_EQ(_toasts.warnings, before + 2);
        EXPECT_FALSE(_panel->open);
        Run(EditorCommandIds::kViewLayoutDesktop, "");
        EXPECT_FALSE(Stored().IsPinned(kNotes));
        EXPECT_EQ(Stored().GetPlace(kNotes), PanelPlace::Bottom);
    }

}  // namespace BECore::Tests
