#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    /// The real layout widget over a folder of its own in an ImGui context with no backend: the layout commands and the stored choice, with no second widget made
    class EditorLayoutSwitchTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("EditorLayoutSwitch");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            _defaultLayout = DefaultEditorLayout();
            // The status bar shows the name of the active scene
            EngineEnvironment::UseSceneManager(New<SceneManager>());
        }

        void TearDown() override {
            _widget.Reset();
            EngineEnvironment::UseSceneManager({});
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui::DestroyContext();
            }
            SetActiveImGuiFonts({});
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            _variable.reset();
            RemoveDirectory(_directory);
        }

        void Start() {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280.0f, 720.0f);
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        [[nodiscard]] EditorLayoutChoice StoredChoice() const {
            EditorSettings settings(_directory);
            settings.Load();
            return settings.GetPreferences().layout;
        }

        Path _directory;
        Optional<ScopedEditorVariable> _variable;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<EditorLayoutWidget> _widget;
    };

    TEST_F(EditorLayoutSwitchTest, TheStoredChoiceIsInForceAtTheFirstFrame) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"phone"})");
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();

        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EXPECT_EQ(_widget->GetLayoutKind(), EditorLayoutKind::Phone);
    }

    TEST_F(EditorLayoutSwitchTest, AnAutoChoiceFollowsTheDefaultOfTheBuild) {
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
    }

    TEST_F(EditorLayoutSwitchTest, ALayoutCommandIsStoredAndInForceInTheNextFrameOfTheSameWidget) {
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EXPECT_EQ(_widget->GetSettings()->GetPreferences().layout, EditorLayoutChoice::Phone);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Phone) << "the choice is kept in the preferences file";

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Desktop);

        // Auto goes back to what the build says, whatever was chosen before
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutAuto);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Auto);
    }

}  // namespace BECore::Tests
