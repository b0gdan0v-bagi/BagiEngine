// Undo around prefabs keeps what a person did: an undo of an apply, a step held across a change of a node file, a revert and a rename.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // One and Two are instances of one file, Two below an inline node
        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Badge" name="One"/>
  <node name="Holder"><components><component type="TransformComponent"/></components><children><node ref="nodes/Badge" name="Two"/></children></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr const char* kBadgeBody = R"(<components>
  <component type="TransformComponent" x="10"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
</components>
<children><node name="Dot"/></children>)";

        constexpr float kBadgeX = 10.0f;
        constexpr float kAppliedX = 50.0f;
        constexpr float kLaterX = 60.0f;

        class PrefabUndoLossTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEnginePrefabUndoLossTest");
                RemoveDirectory(_folder);
                WriteNodeFile("Badge", kBadgeBody);
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                ASSERT_TRUE(_config.LoadFromString(kSceneConfig));
                const NodeFileLoader loader = _images.MakeLoader();
                _manager = LoadSceneManager(_config.GetRoot(), loader);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
                _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scene; });
                _handle = _documents.Add(*_nodes);
            }

            void TearDown() override {
                _handle.Reset();
                _nodes.reset();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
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

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            bool Has(StringView name) const {
                return FindNodeBelow(_scene->GetRootNode(), name) != nullptr;
            }

            static float XOf(const SceneNode& node) {
                return Require(node.GetComponent<TransformComponent>()).GetPosition2D().x;
            }

            static float YOf(const SceneNode& node) {
                return Require(node.GetComponent<TransformComponent>()).GetPosition2D().y;
            }

            /// An edit of a person, as a step of the history
            void Move(SceneNode& node, float x, float y = 0.0f) {
                TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
                SceneEditCapture capture;
                IComponent* const components[] = {&transform};
                History().BeginEdit(*_scene, capture, components);
                transform.SetPosition2D({x, y});
                EXPECT_TRUE(History().CommitEdit(*_scene, capture, "Move"));
            }

            Vector<String> Labels(SceneNode& node) {
                Vector<String> labels;
                for (const InstanceOverride& item : _overrides.Of(node)) {
                    labels.push_back(item.label);
                }
                return labels;
            }

            PrefabApplyResult Apply(SceneNode& node) {
                PrefabApplyResult result = _overrides.ApplyToPrefab(*_scene, PrefabApplyRequest::OfNode(node), History().GetJournal(), _documents, _sync);
                EXPECT_TRUE(result.error.empty()) << result.error.c_str();
                return result;
            }

            PrefabUndoResult Undo(PrefabApplyResult& applied) {
                return InstanceOverrides::UndoApplyToPrefab(*_scene, applied.undo, History().GetJournal(), _documents, _sync);
            }

            static bool Mentions(const Vector<String>& lines, StringView text) {
                for (const String& line : lines) {
                    if (line.find(text.data(), 0, text.size()) != String::npos) {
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

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsWhatWasDoneToTheInstanceSince) {
            Move(Node("One"), kAppliedX);
            const String before = Text("Badge");
            PrefabApplyResult applied = Apply(Node("One"));
            ASSERT_EQ(applied.applied, 1u);
            ASSERT_TRUE(History().AddNode(*_scene, "Star"_intern, &Node("One")));
            Move(Node("One"), kAppliedX, kLaterX);

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_TRUE(Mentions(undone.notes, "'One' was changed after the apply"));
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_TRUE(Has("Star"));
            EXPECT_EQ(YOf(Node("One")), kLaterX);
            EXPECT_EQ(XOf(Node("One")), kAppliedX) << "an override of the old file";
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
            EXPECT_EQ(Labels(Node("One")), (Vector<String>{"name", "TransformComponent.x", "TransformComponent.y", "child Star added"}));
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyLeavesAMovedInstanceWhereItIsThoughItsOldParentIsGone) {
            Move(Node("Two"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("Two"));
            ASSERT_EQ(applied.applied, 1u);
            ASSERT_TRUE(History().MoveNode(*_scene, Node("Two"), nullptr));
            ASSERT_TRUE(History().RemoveNode(*_scene, Node("Holder")));
            Node("Two").SetEditorFlags(EditorFlags::Hidden);

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_TRUE(undone.notes.empty()) << "nothing of it was changed";
            EXPECT_EQ(undone.restored, 1u);
            ASSERT_TRUE(Has("Two"));
            EXPECT_EQ(Node("Two").GetParent(), &_scene->GetRootNode());
            EXPECT_EQ(Node("Two").GetEditorFlags(), EditorFlags::Hidden);
            EXPECT_EQ(XOf(Node("Two")), kAppliedX) << "the override the apply took";
            EXPECT_EQ(XOf(Node("One")), kBadgeX);
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyLeavesASceneThatWasSavedSinceUnsaved) {
            Move(Node("One"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("One"));
            History().MarkSaved();

            EXPECT_TRUE(Undo(applied).error.empty());

            EXPECT_TRUE(History().IsDirty());
        }

        TEST_F(PrefabUndoLossTest, AnApplyLeavesTheSavedSceneUnsaved) {
            Move(Node("One"), kAppliedX);
            History().MarkSaved();

            ASSERT_EQ(Apply(Node("One")).applied, 1u);

            EXPECT_TRUE(History().IsDirty());
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyIsRefusedWhileAnInstanceIsDeletedAndWorksOnceItIsBack) {
            Move(Node("One"), kAppliedX);
            const String before = Text("Badge");
            PrefabApplyResult applied = Apply(Node("One"));
            const String written = Text("Badge");
            ASSERT_TRUE(History().RemoveNode(*_scene, Node("One")));

            const PrefabUndoResult refused = Undo(applied);

            EXPECT_FALSE(refused.error.empty());
            EXPECT_TRUE(refused.retryable);
            EXPECT_EQ(Text("Badge"), written);
            ASSERT_FALSE(applied.undo.Empty());

            ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_TRUE(undone.notes.empty()) << "it came back as the apply left it";
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(XOf(Node("One")), kAppliedX);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
        }

    }  // namespace

}  // namespace BECore::Tests
