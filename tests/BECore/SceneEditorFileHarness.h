#pragma once

// The Scene Editor over a SceneConfig of a folder of the test's own: the real widget, the program's ConfigManager and two loaded scenes.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    /// A SceneConfig of two scenes, `Main` with the node `Box` and `Other` with `Side`; @p main and @p other are more nodes of each
    inline String TwoSceneText(StringView main, StringView other) {
        return Format(R"(<SceneManager contentVersion="{}">
  <scenes>
    <scene type="Scene" name="Main">
      <nodes>
        <node name="Box"/>{}
      </nodes>
    </scene>
    <scene type="Scene" name="Other">
      <nodes>
        <node name="Side"/>{}
      </nodes>
    </scene>
  </scenes>
</SceneManager>
)",
                      kContentVersion, main, other);
    }

    /// How SceneEditorFileHarness::Start opens the widget
    struct SceneEditorStart {
        /// The window is drawn by Frame(), with ImGui set up for a mouse and a keyboard
        bool open = false;
        /// The folder holds node files too: the scenes are made from them, and the widget reads and writes them there
        bool nodeFiles = false;
    };

    /// The widget, its window closed unless a case asks; no watcher runs, so a change of the file is read by a ReloadConfig alone
    class SceneEditorFileHarness {
    public:
        SceneEditorFileHarness() = default;
        SceneEditorFileHarness(const SceneEditorFileHarness&) = delete;
        SceneEditorFileHarness& operator=(const SceneEditorFileHarness&) = delete;

        ~SceneEditorFileHarness() {
            Stop();
        }

    protected:
        /// Tall enough that a card of the inspector under the hierarchy shows its fields
        static constexpr ImVec2 kEditorDisplaySize{1280.0f, 2400.0f};

        /// Loads the `SceneConfig.xml` of @p configFolder and opens the widget over it; a failure is fatal for the case
        void Start(const Path& configFolder, const SceneEditorStart& start = {}) {
            CoreManager::GetSceneEditHistory().Clear();
            _config = MakeUnique<ScopedShippedConfig>(configFolder);
            if (start.nodeFiles) {
                _nodeFiles = MakeUnique<FileSystem>();
                ASSERT_TRUE(_nodeFiles->Mount(MountPoints::config, configFolder));
                _images = MakeUnique<NodeFileImages>(*_nodeFiles);
                _scenes = LoadSceneManagerFromConfig(CoreManager::GetConfigManager(), *_images);
            } else {
                _scenes = LoadSceneManagerFromConfig();
            }
            _scenes->Initialize();
            EngineEnvironment::UseSceneManager(_scenes);
            CoreManager::GetPlaySession().BeginEditing();
            ImGui::CreateContext();
            _editor = New<SceneEditorWidget>();
            _editor->SetOpen(start.open);
            if (start.nodeFiles) {
                _editor->SetNodeFileSystem(*_nodeFiles);
                _editor->SetNodeFileImages(*_images);
            }
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_editor->Initialize(widgetConfig));
            if (!start.open) {
                _editor->Update();
                return;
            }
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kEditorDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            io.ConfigMacOSXBehaviors = false;
            io.Fonts->AddFontDefault();
            Frame();
            ImGui::SetWindowSize("Scene Editor", kEditorDisplaySize);
            Frame();
        }

        /// A frame of the open window
        void Frame() const {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0.0f, 0.0f});
            _editor->Update();
            ImGui::Render();
        }

        /// Takes back what Start() did; nothing without one
        void Stop() {
            if (!_config) {
                return;
            }
            _editor.Reset();
            ImGui::DestroyContext();
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            _scenes.Reset();
            _images.reset();
            _nodeFiles.reset();
            _config.reset();
            CoreManager::GetSceneEditHistory().Clear();
        }

        void Run(PoolString command) const {
            EditorCommandEvent::Emit(command);
            _editor->Update();
        }

        Scene& GetScene(PoolString name) const {
            return Require(_scenes->GetSceneByName(name));
        }

        bool Has(PoolString scene, const char* node) const {
            return FindNodeBelow(GetScene(scene).GetRootNode(), node) != nullptr;
        }

        /// An unsaved edit of the active scene
        void AddMine() const {
            GetScene("Main"_intern).CreateNode("Mine"_intern)->SetGenerated(false);
            CoreManager::GetSceneEditHistory().MarkChangedOutside();
        }

        UniquePtr<ScopedShippedConfig> _config;
        UniquePtr<FileSystem> _nodeFiles;
        UniquePtr<NodeFileImages> _images;
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<SceneEditorWidget> _editor;
    };

}  // namespace BECore::Tests
