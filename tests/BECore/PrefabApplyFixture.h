#pragma once

// First: InstanceOverrides.h keys a HashMap by PoolString without including the hash, and a later include is too late.
// clang-format off
#include <BECore/PoolString/PoolStringMap.h>
// clang-format on

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline constexpr const char* kLeafBody = R"(<components><component type="TransformComponent" x="7"/></components>)";
    inline constexpr const char* kPanelBody = R"(<children><node ref="nodes/Leaf" name="Inner"/></children>)";
    inline constexpr const char* kScreenBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Plate" width="200" height="100"><children>
    <element type="UIElement" name="Seat" width="10" height="10"/>
    <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="ApplyProbe"/></components></element>
  </children></element>
</elements></component></components>)";

    /// The history of the scenes is emptied and editing begins: what a case that applies or follows a node file needs of the services
    inline void BeginEditingServices() {
        CoreManager::GetSceneEditHistory().Clear();
        CoreManager::GetPlaySession().Reset();
        CoreManager::GetPlaySession().BeginEditing();
    }

    /// Takes back what a case set in the services, also when it failed half way; the scene manager goes last
    inline void EndEditingServices() {
        CoreManager::GetPlaySession().Reset();
        CoreManager::GetSceneEditHistory().Clear();
        EngineEnvironment::UseSceneManager({});
    }

    /// A scene of node file instances over a content root of the case's own, with what an apply to prefab works through. A suite makes its folder,
    /// writes its node files and then loads its scene config
    class PrefabApplyFixture : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            // The document source reads the scene, so it goes before the services give the scene up
            _handle.Reset();
            _nodes.reset();
            EndEditingServices();
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        void MakeFolder(const char* name) {
            _folder = TestTempDirectory(name);
            RemoveDirectory(_folder);
        }

        /// Loads @p sceneConfig through the node files written so far and begins editing its scene `Main`. Use through ASSERT_NO_FATAL_FAILURE
        void LoadScene(const char* sceneConfig) {
            _fileSystem.AddContentRoot(_folder / "root");
            _fileSystem.Initialize();
            ASSERT_TRUE(_config.LoadFromString(sceneConfig));
            const NodeFileLoader loader = _images.MakeLoader();
            _manager = LoadSceneManager(_config.GetRoot(), loader);
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            EngineEnvironment::UseSceneManager(_manager);
            BeginEditingServices();
            _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scene; });
            _handle = _documents.Add(*_nodes);
        }

        Path NodeFile(StringView name) const {
            return _folder / "root" / "config" / "nodes" / Format("{}.xml", name);
        }

        void WriteNodeFile(StringView name, StringView body) const {
            WriteFile(NodeFile(name), Format(R"(<node name="{}" contentVersion="{}">{}</node>)", name, kContentVersion, body));
        }

        String Text(StringView name) const {
            return ReadFile(NodeFile(name));
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(_scene->GetRootNode(), name));
        }

        static SceneNode& Below(SceneNode& node, StringView name) {
            return Require(FindNodeBelow(node, name));
        }

        static TransformComponent& TransformOf(const SceneNode& node) {
            return Require(node.GetComponent<TransformComponent>());
        }

        static float XOf(const SceneNode& node) {
            return TransformOf(node).GetPosition2D().x;
        }

        static UICanvasComponent& CanvasOf(const SceneNode& node) {
            return Require(node.GetComponent<UICanvasComponent>());
        }

        /// What a person does: the writes go through the history, so the journal has them
        template <typename TWrite>
        void Edit(std::initializer_list<IComponent*> components, TWrite write) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneEditCapture capture;
            history.BeginEdit(*_scene, capture, Span<IComponent* const>(components.begin(), components.size()));
            write();
            EXPECT_TRUE(history.CommitEdit(*_scene, capture, "Edit"));
        }

        void EditX(SceneNode& node, float x) {
            Edit({&TransformOf(node)}, [&] { TransformOf(node).SetPosition2D({x, 0.0f}); });
        }

        /// What @p node and below still override but its own name, which an instance has of its own
        Vector<String> Labels(SceneNode& node) {
            Vector<String> labels;
            for (const InstanceOverride& item : _overrides.Of(node)) {
                if (item.label != "name") {
                    labels.push_back(item.label);
                }
            }
            return labels;
        }

        InstanceOverride ItemOf(SceneNode& node, StringView label) {
            for (const InstanceOverride& item : _overrides.Of(node)) {
                if (StringView(item.label.data(), item.label.size()) == label) {
                    return item;
                }
            }
            ADD_FAILURE() << "no item " << String(label).c_str();
            return {};
        }

        PrefabApplyResult Apply(const PrefabApplyRequest& request) {
            return _overrides.ApplyToPrefab(*_scene, request, CoreManager::GetSceneEditHistory().GetJournal(), _documents, _sync);
        }

        /// Null, with the failure, when the document cannot be opened
        NodeFileDocument* DocumentOf(StringView name) {
            const std::expected<ContentDocument*, ControlError> opened = _documents.Open(Format("config/nodes/{}.xml", name));
            EXPECT_TRUE(opened.has_value());
            return opened ? static_cast<NodeFileDocument*>(*opened) : nullptr;
        }

        /// Fills the history of @p document to its cap with writes that leave it as it was
        static void FillHistory(NodeFileDocument& document) {
            for (size_t i = 0; i < CommandHistory::kMaxSteps; ++i) {
                const auto toggle = [i](NodeFormEdit& edit) -> StructureEdit {
                    edit.node.remove_attribute("layer");
                    if (i % 2 == 0) {
                        edit.node.append_attribute("layer").set_value(1);
                    }
                    return {};
                };
                ASSERT_TRUE(document.ChangeForm({}, toggle, "Fill").has_value());
            }
            ASSERT_EQ(document.PeekHistory().GetPosition(), CommandHistory::kMaxSteps);
            ASSERT_FALSE(document.HasUnsavedEdits());
        }

        static bool Mentions(const Vector<String>& lines, StringView text) {
            for (const String& line : lines) {
                if (Contains(line, text)) {
                    return true;
                }
            }
            return false;
        }

        Path _folder;
        FileSystem _fileSystem;
        NodeFileImages _images{_fileSystem};
        NodeFileSync _sync{_images};
        XmlDocument _config;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        InstanceOverrides _overrides{_images};
        ContentDocuments _documents;
        UniquePtr<NodeFileDocumentSource> _nodes;
        ContentDocumentsHandle _handle;
    };

}  // namespace BECore::Tests
