#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// `Main`, with a node for each family of write, and `Second`, a scene that is never the active one unless a case makes it
    inline constexpr const char* kUndoScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Thing"><components>
      <component type="TransformComponent" x="1" y="2"/>
      <component type="RectComponent" width="3" height="4"/>
    </components></node>
    <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
    <node name="Group"><children>
      <node name="Cell" layer="1"/>
      <node name="Other"/>
    </children></node>
  </nodes></scene>
  <scene type="Scene" name="Second"><nodes><node name="Foreign"/></nodes></scene>
</scenes></SceneManager>)";

    /// The scene of every `SceneStructureEditedEvent` published while it lives
    class StructureEvents : public SubscriptionHolder {
    public:
        StructureEvents() {
            Subscribe<SceneEvents::SceneStructureEditedEvent, &StructureEvents::OnEdited>(this);
        }

        Vector<const Scene*> scenes;

    private:
        void OnEdited(const SceneEvents::SceneStructureEditedEvent& event) {
            scenes.push_back(event.scene);
        }
    };

    /// What a suite of the control methods of a scene stands on. A suite registers its own methods; a call carries `_client`, which is the
    /// engine's own call until the suite opens one
    class SceneControlFixture : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        /// Loads the scene config @p xml with `Main` as the scene and the active one. A failure is fatal: call through ASSERT_NO_FATAL_FAILURE
        void LoadScenes(const char* xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            _active = _scene;
        }

        /// The history first: its steps point into the scenes
        void TearDown() override {
            _history.Clear();
            _manager.Reset();
        }

        ControlReply CallAs(const IntrusivePtr<ControlClient>& client, StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params, client);
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallAs(_client, method, params);
        }

        /// The whole scene as `scene_snapshot` writes it, runtime ids included; the suite registers that method
        String Snapshot() {
            const ControlReply reply = Call("scene_snapshot");
            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            return RawOf(reply.Result(), "snapshot");
        }

        ControlService _service;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        Scene* _active = nullptr;  // what the provider gives
        SceneEditHistory _history;
        IntrusivePtr<ControlClient> _client;
    };

}  // namespace BECore::Tests
