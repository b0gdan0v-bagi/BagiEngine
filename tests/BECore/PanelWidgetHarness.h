#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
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
    class PanelWidgetHarness : public ::testing::Test, public ImGuiHarness {
    protected:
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
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            _variable.reset();
            RemoveDirectory(_directory);
        }

        /// A new editor over the same folder
        void Start() {
            // Without the index of the harness: the suites over this one arm their own
            StartImGui({.displaySize = ImVec2(1280.0f, 720.0f), .configFlags = ImGuiConfigFlags_DockingEnable, .itemIndex = false});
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
            StopImGui();
        }

        void OnBeforeNewFrame() override {
            RenderEvents::ImGuiNewFrameEvent::Emit();
        }

        void OnDraw() override {
            _widget->Update();
            _notes->Draw();
            _sheet->Draw();
            DrawMore();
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
        Optional<WindowedPanel> _notes;
        Optional<WindowedPanel> _sheet;
        IntrusivePtr<EditorLayoutWidget> _widget;
    };

}  // namespace BECore::Tests
