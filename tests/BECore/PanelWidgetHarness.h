#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    /// A panel of the catalogue as the widget's panels are, its window drawn while it is open
    class WindowedPanel : public IEditorPanel {
    public:
        explicit WindowedPanel(PoolString id)
            : _id(id), _handle(EditorPanelRegistry::GetInstance().Register(id, *this)),
              _listed(PanelCatalog::GetInstance().Register({id, String(id.ToStringView()), String(id.ToStringView()), {}, {}, PanelPlace::Bottom, 0, this})) {}

        [[nodiscard]] bool IsOpen() const override {
            return open;
        }
        void SetOpen(bool value) override {
            open = value;
        }

        void Draw() {
            if (open) {
                ImGui::Begin(_id.CStr(), &open);
                if (IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get()) {
                    host->DrawPanelHeader(_id);
                }
                ImGui::End();
            }
        }

        bool open = false;

    private:
        PoolString _id;
        EditorPanelHandle _handle;
        PanelCatalogHandle _listed;
    };

    /// The real layout widget over a folder of its own in an ImGui context with no backend, with the panels `Notes` and `Sheet`
    class PanelWidgetHarness : public ::testing::Test {
    protected:
        static constexpr int kSettleFrames = 4;

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("PanelWidget");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            _defaultLayout = DefaultEditorLayout();
            // The status bar shows the name of the active scene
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

        /// A new editor over the same folder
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
            _notes.emplace("Notes"_intern);
            _sheet.emplace("Sheet"_intern);
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            Settle();
        }

        void Stop() {
            _widget.Reset();
            _notes.reset();
            _sheet.reset();
            ImGui::DestroyContext();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                RenderEvents::ImGuiNewFrameEvent::Emit();
                ImGui::NewFrame();
                _widget->Update();
                _notes->Draw();
                _sheet->Draw();
                DrawMore();
                ImGui::Render();
            }
        }

        /// The panels a test adds, drawn after the harness's own
        virtual void DrawMore() {}

        void Run(PoolString command, StringView argument = "Notes") {
            EditorCommandEvent::Emit(command, String(argument));
            Settle();
        }

        Path _directory;
        Optional<ScopedEditorVariable> _variable;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        Optional<WindowedPanel> _notes;
        Optional<WindowedPanel> _sheet;
        IntrusivePtr<EditorLayoutWidget> _widget;
    };

}  // namespace BECore::Tests
