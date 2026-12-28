#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/SceneDialogsModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTwoScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Branch"><children><node name="Leaf"/></children></node>
    <node name="Locked"/>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes><node name="Elsewhere"/></nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kTransform = "TransformComponent";
        constexpr StringView kNoSuchType = "NoSuchComponent";
        constexpr StringView kNewName = "Fresh";
        constexpr StringView kTakenRef = "nodes/Taken";

        /// What the dialogs told the rest of the editor
        class DialogEvents : public SubscriptionHolder {
        public:
            DialogEvents() {
                Subscribe<SceneNodeAddedEvent, &DialogEvents::OnNodeAdded>(this);
                Subscribe<SceneNodeFileMadeEvent, &DialogEvents::OnNodeFileMade>(this);
            }

            int nodeFilesMade = 0;
            SceneNode* lastInstance = nullptr;

            int nodesAdded = 0;
            SceneNode* lastParent = nullptr;
            const Scene* lastScene = nullptr;

        private:
            void OnNodeFileMade(const SceneNodeFileMadeEvent& event) {
                ++nodeFilesMade;
                lastInstance = event.instance;
            }
            void OnNodeAdded(const SceneNodeAddedEvent& event) {
                ++nodesAdded;
                lastParent = event.parent;
                lastScene = event.scene;
            }
        };

    }  // namespace

    /// The Add Node and Add Component dialogs' model over a scene of a manager that is the active one of `CoreManager`, with no ImGui
    class SceneDialogsModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            History().Clear();
            CoreManager::GetPlaySession().BeginEditing();
            // The files of New Node File: a folder of this test, never the repository's config
            _folder = TestTempDirectory("BagiEngineSceneDialogsModelTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "nodes" / "Taken.xml", Format(R"(<node name="Taken" contentVersion="{}"/>)", kContentVersion));
            _fileSystem.AddContentRoot(_folder / "root");
            ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay"));
            _fileSystem.Initialize();
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kTwoScenes));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->SetActiveScene("Main"_intern);
            _scene = &Require(_manager->GetActiveScene());
            _model = New<SceneDialogsModel>();
            _model->Initialize();
            _model->SetFileSystem(_fileSystem);
        }

        void TearDown() override {
            _model.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            History().Clear();
            CoreManager::GetPlaySession().Reset();
            RemoveDirectory(_folder);
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        SceneDialogsView& View() {
            return _model->GetView();
        }

        SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(_scene->GetRootNode(), name));
        }

        bool Command(const PoolString& id, StringView argument = {}) {
            return _model->RunCommand(id.ToStringView(), argument);
        }

        void RequestAddNode(SceneNode* parent) {
            SceneAddNodeRequestEvent::Emit(_scene, parent);
            _model->Update();
        }

        void RequestAddComponent(SceneNode* node) {
            SceneAddComponentRequestEvent::Emit(_scene, node);
            _model->Update();
        }

        void RequestNewNodeFile(SceneNode* node) {
            SceneNewNodeFileRequestEvent::Emit(_scene, node);
            _model->Update();
        }

        void TypeRef(StringView ref) {
            View().nodeFileRef.assign(ref.data(), ref.size());
            _model->Update();
        }

        [[nodiscard]] bool OverlayHas(StringView ref) const {
            const String file = Format("{}.xml", ref);
            return PathExists(_folder / "overlay" / "config" / StringView(file));
        }

        Path _folder;
        FileSystem _fileSystem;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        IntrusivePtr<SceneDialogsModel> _model;
        DialogEvents _events;
    };

    TEST_F(SceneDialogsModelTest, TheNameStartsAsChildNodeUnderANodeAndAsNewNodeAtTheRoot) {
        RequestAddNode(&Node("Branch"));
        EXPECT_TRUE(View().addNodeOpen);
        EXPECT_EQ(View().nodeName, "ChildNode");
        EXPECT_TRUE(View().canAdd);

        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsCancel));
        EXPECT_FALSE(View().addNodeOpen);

        RequestAddNode(nullptr);
        EXPECT_EQ(View().nodeName, "NewNode");
    }

    TEST_F(SceneDialogsModelTest, ANameTheHierarchyRefusesCannotBeAddedAndOkAddsNothingThen) {
        RequestAddNode(&Node("Branch"));
        for (const StringView refused : {StringView(""), StringView("  \t ")}) {
            View().nodeName.assign(refused.data(), refused.size());
            _model->Update();
            EXPECT_FALSE(View().canAdd);

            EXPECT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));
            EXPECT_TRUE(View().addNodeOpen);
        }
        EXPECT_EQ(_events.nodesAdded, 0);
    }

    TEST_F(SceneDialogsModelTest, OkAddsAnAuthoredChildUnderTheParentAndTellsIt) {
        SceneNode& branch = Node("Branch");
        RequestAddNode(&branch);
        View().nodeName.assign(kNewName.data(), kNewName.size());

        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));

        SceneNode& added = Node(kNewName);
        EXPECT_EQ(added.GetParent(), &branch);
        EXPECT_FALSE(added.IsGenerated()) << "an authored node, so Save writes it";
        EXPECT_FALSE(View().addNodeOpen);
        EXPECT_EQ(_events.nodesAdded, 1);
        EXPECT_EQ(_events.lastParent, &branch);
        EXPECT_EQ(_events.lastScene, _scene);
    }

    TEST_F(SceneDialogsModelTest, AnAddAtTheRootGoesUnderTheRootNode) {
        RequestAddNode(nullptr);
        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));

        EXPECT_EQ(Node("NewNode").GetParent(), &_scene->GetRootNode());
        EXPECT_EQ(_events.lastParent, &_scene->GetRootNode());
    }

    TEST_F(SceneDialogsModelTest, ANodeRemovedWhileTheDialogIsOpenClosesItAndOkAddsNothing) {
        SceneNode& branch = Node("Branch");
        RequestAddNode(&branch);
        ASSERT_TRUE(View().addNodeOpen);

        _scene->GetRootNode().RemoveChild(&branch);
        EXPECT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));

        EXPECT_FALSE(View().addNodeOpen);
        EXPECT_EQ(_events.nodesAdded, 0);
    }

    TEST_F(SceneDialogsModelTest, ANodeMadeAtTheAddressOfATargetAClientRemovedGetsNoChild) {
        // A nested node: the scene's list of loaded nodes keeps a top-level one alive after its removal
        const SceneNode* const removed = &Node("Leaf");
        RequestAddNode(&Node("Leaf"));

        ASSERT_TRUE(History().RemoveNode(*_scene, Node("Leaf")));
        SceneEvents::SceneStructureEditedEvent::Emit(_scene);
        const IntrusivePtr<SceneNode> made = History().AddNode(*_scene, "Leaf"_intern, &Node("Branch"));
        ASSERT_EQ(made.Get(), removed) << "the pool no longer reuses the address, so this case shows nothing";
        EXPECT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));

        EXPECT_FALSE(View().addNodeOpen);
        EXPECT_EQ(_events.nodesAdded, 0);
    }

    TEST_F(SceneDialogsModelTest, AnUndoThatTakesOutTheAddedNodeClosesTheDialogOpenOnIt) {
        RequestAddNode(&Node("Branch"));
        View().nodeName.assign(kNewName.data(), kNewName.size());
        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));
        ASSERT_EQ(History().GetSteps().GetStepCount(), 1u);
        RequestAddComponent(&Node(kNewName));
        ASSERT_TRUE(View().addComponentOpen);

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        _model->Update();

        EXPECT_EQ(FindNodeBelow(_scene->GetRootNode(), kNewName), nullptr);
        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, ARestoreOfTheScenesClosesTheDialogAtOnce) {
        RequestAddComponent(&Node("Branch"));
        ASSERT_TRUE(View().addComponentOpen);

        ScenesWillRestoreEvent::Emit();

        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, ASwitchOfTheActiveSceneClosesTheDialogOnTheNextUpdate) {
        RequestAddComponent(&Node("Branch"));
        ASSERT_TRUE(View().addComponentOpen);

        _manager->SetActiveScene("Other"_intern);
        _model->Update();

        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, AnAttachToAProgramClosesTheOpenDialog) {
        RequestAddComponent(&Node("Branch"));
        ASSERT_TRUE(View().addComponentOpen);
        FakeControlEndpoint endpoint(R"(<node name="Remote"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach("ws://127.0.0.1:8765").has_value());

        _model->Update();

        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, TheSceneRootGetsNoAddComponentDialog) {
        RequestAddComponent(&_scene->GetRootNode());

        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, ANodeMadeAtRunTimeOpensNoDialog) {
        const IntrusivePtr<SceneNode> made = Node("Branch").AddChild("Made"_intern);
        RequestAddNode(made.Get());
        EXPECT_FALSE(View().addNodeOpen);
        RequestAddComponent(made.Get());
        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, ANodeThatTurnsOutMadeAtRunTimeWhileTheAddNodeDialogIsOpenGetsNoChild) {
        RequestAddNode(&Node("Branch"));
        const size_t before = Node("Branch").GetChildren().size();
        Node("Branch").SetGenerated(true);

        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));

        EXPECT_EQ(Node("Branch").GetChildren().size(), before);
        EXPECT_FALSE(View().addNodeOpen);
    }

    // The hierarchy offers no Add Node on a locked node; the dialog itself asks nothing of the lock
    TEST_F(SceneDialogsModelTest, TheAddNodeDialogTakesNoNoticeOfALock) {
        SceneNode& branch = Node("Branch");
        branch.SetEditorFlags(EditorFlags::Locked);
        const size_t before = branch.GetChildren().size();

        RequestAddNode(&branch);
        ASSERT_TRUE(View().addNodeOpen);
        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddNode));

        EXPECT_EQ(branch.GetChildren().size(), before + 1);
    }

    TEST_F(SceneDialogsModelTest, ARequestForANodeOfAnotherSceneOrNoNodeOpensNothing) {
        SceneAddNodeRequestEvent::Emit(_manager->GetSceneByName("Other"_intern), nullptr);
        EXPECT_FALSE(View().addNodeOpen);

        RequestAddComponent(nullptr);
        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, ATypeAddsAComponentToTheNodeAsAStepThatUndoTakesBack) {
        SceneNode& leaf = Node("Leaf");
        RequestAddComponent(&leaf);
        ASSERT_TRUE(View().addComponentOpen);

        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddComponent, kTransform));

        EXPECT_NE(leaf.GetComponent(kTransform), nullptr);
        EXPECT_FALSE(View().addComponentOpen);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(leaf.GetComponent(kTransform), nullptr);
    }

    TEST_F(SceneDialogsModelTest, AnUnknownTypeNameAddsNothingAndKeepsTheDialogOpen) {
        SceneNode& leaf = Node("Leaf");
        RequestAddComponent(&leaf);

        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsAddComponent, kNoSuchType));

        EXPECT_TRUE(leaf.GetComponents().empty());
        EXPECT_TRUE(View().addComponentOpen);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneDialogsModelTest, ALockedNodeIsNotOfferedAComponent) {
        SceneNode& locked = Node("Locked");
        locked.SetEditorFlags(EditorFlags::Locked);

        RequestAddComponent(&locked);

        EXPECT_FALSE(View().addComponentOpen);
    }

    TEST_F(SceneDialogsModelTest, TheListHoldsTheRegisteredComponentsWithTheirClassNames) {
        bool hasTransform = false;
        for (const SceneComponentRow& row : View().components) {
            hasTransform = hasTransform || row.typeName == kTransform;
            EXPECT_NE(row.label.find(row.typeName), String::npos) << "the label is the icon and the class name";
        }
        EXPECT_TRUE(hasTransform);
    }

    TEST_F(SceneDialogsModelTest, NewNodeFileOpensWithARefMadeFromTheNodesNameAndTheOkOfAFreeRefIsOffered) {
        RequestNewNodeFile(&Node("Branch"));

        EXPECT_TRUE(View().nodeFileOpen);
        EXPECT_EQ(View().nodeFileRef, "nodes/Branch");
        EXPECT_TRUE(View().canMakeNodeFile);
        EXPECT_TRUE(View().nodeFileError.empty());
        EXPECT_FALSE(View().addNodeOpen);
    }

    TEST_F(SceneDialogsModelTest, ARefThatIsTakenOrNoRefIsRefusedWithALineAndOkChangesNothing) {
        SceneNode& branch = Node("Branch");
        RequestNewNodeFile(&branch);
        for (const StringView refused : {kTakenRef, StringView("bad ref"), StringView("../escape"), StringView("")}) {
            TypeRef(refused);
            EXPECT_FALSE(View().canMakeNodeFile) << String(refused).c_str();
            EXPECT_FALSE(View().nodeFileError.empty()) << String(refused).c_str();

            ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsNewNodeFile));
            EXPECT_TRUE(View().nodeFileOpen) << "the dialog stays open to correct the name";
            EXPECT_EQ(Node("Branch").GetSourceRef(), PoolString());
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        }
        EXPECT_EQ(_events.nodeFilesMade, 0);

        TypeRef("nodes/Fresh");
        EXPECT_TRUE(View().canMakeNodeFile);
        EXPECT_TRUE(View().nodeFileError.empty());
    }

    TEST_F(SceneDialogsModelTest, OkWritesTheFileAndTheNodeBecomesItsInstanceAsOneStepThatUndoTakesBack) {
        RequestNewNodeFile(&Node("Branch"));
        TypeRef("nodes/Fresh");

        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsNewNodeFile));

        EXPECT_FALSE(View().nodeFileOpen);
        EXPECT_TRUE(OverlayHas("nodes/Fresh"));
        EXPECT_EQ(_events.nodeFilesMade, 1);
        SceneNode& instance = Node("Branch");
        EXPECT_EQ(&instance, _events.lastInstance);
        EXPECT_EQ(instance.GetSourceRef(), "nodes/Fresh"_intern);
        EXPECT_NE(FindNodeBelow(instance, "Leaf"), nullptr) << "the children went into the file";
        EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Node("Branch").GetSourceRef(), PoolString());
        EXPECT_NE(FindNodeBelow(Node("Branch"), "Leaf"), nullptr);
        EXPECT_TRUE(OverlayHas("nodes/Fresh")) << "the file stays after an undo";
    }

    TEST_F(SceneDialogsModelTest, ANodeThatCannotBecomeAFileOpensTheDialogWithTheReasonAndOkIsOff) {
        // A leaf below a locked parent: refused, and the dialog says why
        Node("Branch").SetEditorFlags(EditorFlags::Locked);
        RequestNewNodeFile(&Node("Leaf"));

        EXPECT_TRUE(View().nodeFileOpen);
        EXPECT_FALSE(View().canMakeNodeFile);
        EXPECT_FALSE(View().nodeFileError.empty());
        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsNewNodeFile));
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(OverlayHas("nodes/Leaf"));
    }

    TEST_F(SceneDialogsModelTest, CancelAndAChangedSceneCloseTheNewNodeFileDialog) {
        RequestNewNodeFile(&Node("Branch"));
        ASSERT_TRUE(Command(EditorCommandIds::kSceneDialogsCancel));
        EXPECT_FALSE(View().nodeFileOpen);

        RequestNewNodeFile(&Node("Branch"));
        ASSERT_TRUE(View().nodeFileOpen);
        ASSERT_TRUE(History().RemoveNode(*_scene, Node("Branch")));
        _model->Update();
        EXPECT_FALSE(View().nodeFileOpen);

        EXPECT_EQ(_events.nodeFilesMade, 0);
    }

    TEST_F(SceneDialogsModelTest, ARequestForNoNodeOrANodeOfAnotherSceneOpensNoNodeFileDialog) {
        RequestNewNodeFile(nullptr);
        EXPECT_FALSE(View().nodeFileOpen);
        SceneNewNodeFileRequestEvent::Emit(_manager->GetSceneByName("Other"_intern), &Node("Branch"));
        EXPECT_FALSE(View().nodeFileOpen);
    }

    TEST_F(SceneDialogsModelTest, ACommandOfAnotherModelIsNotTaken) {
        EXPECT_FALSE(Command(EditorCommandIds::kLayoutsSaveDialogSave));
    }

}  // namespace BECore::Tests
