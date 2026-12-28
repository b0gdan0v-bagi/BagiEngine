#pragma once

// The Scene Editor over a SceneConfig of a folder of the test's own: the real widget, the program's ConfigManager and two loaded scenes.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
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

    /// The widget with its window closed; no watcher runs, so a change of the file is read by a ReloadConfig alone
    class SceneEditorFileHarness {
    public:
        SceneEditorFileHarness() = default;
        SceneEditorFileHarness(const SceneEditorFileHarness&) = delete;
        SceneEditorFileHarness& operator=(const SceneEditorFileHarness&) = delete;

        ~SceneEditorFileHarness() {
            Stop();
        }

    protected:
        /// Loads the `SceneConfig.xml` of @p configFolder and opens the widget over it; a failure is fatal for the case
        void Start(const Path& configFolder) {
            CoreManager::GetSceneEditHistory().Clear();
            _config = MakeUnique<ScopedShippedConfig>(configFolder);
            _scenes = LoadSceneManagerFromConfig();
            _scenes->Initialize();
            EngineEnvironment::UseSceneManager(_scenes);
            CoreManager::GetPlaySession().BeginEditing();
            ImGui::CreateContext();
            _editor = New<SceneEditorWidget>();
            _editor->SetOpen(false);
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_editor->Initialize(widgetConfig));
            _editor->Update();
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
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<SceneEditorWidget> _editor;
    };

}  // namespace BECore::Tests
