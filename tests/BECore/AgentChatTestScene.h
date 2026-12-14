#pragma once

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A scene that is the active one of `CoreManager`, with an empty edit history, and steps of it that name their author as the control API does.
    /// `EngineEnvironment::EnsureCoreServices()` has run before it is made
    class AgentChatTestScene {
    public:
        static constexpr StringView kBoardScene = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Board"/></nodes></scene></scenes></SceneManager>)";

        /// @p xml declares the scene `Main`
        explicit AgentChatTestScene(StringView xml = kBoardScene) {
            History().Clear();
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(String(xml).c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->SetActiveScene("Main"_intern);
            _scene = &Require(_manager->GetActiveScene());
            History().SetAuthorSource([this] { return _author; });
        }

        ~AgentChatTestScene() {
            History().SetAuthorSource({});
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            History().Clear();
        }

        AgentChatTestScene(const AgentChatTestScene&) = delete;
        AgentChatTestScene& operator=(const AgentChatTestScene&) = delete;

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        Scene& GetScene() {
            return *_scene;
        }

        /// A step that adds a node called @p name, made by @p author
        void AddStep(StringView name, StringView author) {
            _author = String(author);
            ASSERT_TRUE(History().AddNode(*_scene, PoolString::Intern(name)));
        }

        [[nodiscard]] SceneNode* Find(StringView name) {
            return FindNodeBelow(_scene->GetRootNode(), name);
        }

    private:
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        String _author;
    };

}  // namespace BECore::Tests
