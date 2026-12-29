// A node file that changed on disk reaches the instances of the edited scenes, each of which keeps its own difference to the file.

#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/ClipRectComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ConfigEvents.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // One and Two are instances at the top, Three holds an instance a patch added and lacks a component of its file, Below stands under an inline node
        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Badge" name="One"/>
  <node ref="nodes/Badge" name="Two"><components><component type="QuadRendererComponent"><color r="200" g="2" b="3" a="255"/></component></components></node>
  <node ref="nodes/Badge" name="Three">
    <patch-remove at-path="components[type=ClipRectComponent]"/>
    <patch-add at-path="children[Added]"><node ref="nodes/Leaf" name="Added"/></patch-add>
  </node>
  <node ref="nodes/Panel"/>
  <node name="Holder"><components><component type="TransformComponent"/></components><children><node ref="nodes/Badge" name="Below"/></children></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr const char* kQuad = R"(<component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>)";
        constexpr const char* kRedQuad = R"(<component type="QuadRendererComponent"><color r="9" g="2" b="3" a="255"/></component>)";
        constexpr const char* kTwoRedQuad = R"(<component type="QuadRendererComponent"><color r="200" g="2" b="3" a="255"/></component>)";
        constexpr const char* kClip = R"(<component type="ClipRectComponent"/>)";
        constexpr const char* kRect = R"(<component type="RectComponent" width="30" height="40"/>)";
        constexpr const char* kClickable = R"(<component type="ClickableComponent" actionName="badge"/>)";
        constexpr const char* kDot = R"(<node name="Dot"><components><component type="TransformComponent" x="1"/></components></node>)";
        constexpr const char* kStar = R"(<node name="Star"/>)";

        /// @p levels nodes one inside another, with @p inside below the deepest
        String NodeChain(size_t levels, StringView inside = {}) {
            String chain(inside);
            for (size_t level = 0; level < levels; ++level) {
                chain = Format(R"(<node name="Link"><children>{}</children></node>)", chain);
            }
            return chain;
        }

        constexpr const char* kPanelChildren = R"(<node ref="nodes/Leaf" name="Inner"><components><component type="TransformComponent" y="2"/></components></node>)";

        constexpr float kBadgeX = 10.0f;
        constexpr float kNewX = 50.0f;
        constexpr float kLeafX = 7.0f;
        constexpr float kDrawnX = 90.0f;
        constexpr float kPersonX = 33.0f;
        constexpr float kInnerY = 2.0f;
        constexpr uint8_t kBadgeRed = 1;
        constexpr uint8_t kTwoRed = 200;
        constexpr uint8_t kNewRed = 9;
        constexpr size_t kBadgeInstances = 4;

        /// What a Badge file holds; the default is what the scene is loaded from
        struct Badge {
            float x = kBadgeX;
            String components = Format("{}{}{}", kRect, kQuad, kClip);
            String children = kDot;
            StringView attributes;
        };

        /// How often a holder of pointers into the scenes was told to drop them and to look up again
        struct RestoreRecorder : SubscriptionHolder {
            RestoreRecorder() {
                Subscribe<ScenesWillRestoreEvent, &RestoreRecorder::OnWillRestore>(this);
                Subscribe<ScenesRestoredEvent, &RestoreRecorder::OnRestored>(this);
            }

            void OnWillRestore() {
                ++dropped;
            }

            void OnRestored() {
                ++restored;
            }

            int32_t dropped = 0;
            int32_t restored = 0;
        };

        class NodeFileSyncTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineNodeFileSyncTest");
                RemoveDirectory(_folder);
                WriteBadge({});
                WriteLeaf(kLeafX);
                WritePanel(0.0f);
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                ASSERT_NO_FATAL_FAILURE(LoadScene());
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            /// The scene of kSceneConfig, loaded through the images in place of the one held. Use through ASSERT_NO_FATAL_FAILURE
            void LoadScene() {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                ASSERT_TRUE(_config.LoadFromString(kSceneConfig));
                const NodeFileLoader loader = _images.MakeLoader();
                _manager = LoadSceneManager(_config.GetRoot(), loader);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                EngineEnvironment::UseSceneManager(_manager);
            }

            Path NodeFile(StringView name) const {
                return _folder / "root" / "config" / "nodes" / Format("{}.xml", name);
            }

            void WriteNodeFile(StringView name, StringView attributes, StringView components, StringView children) const {
                WriteFile(NodeFile(name),
                          Format(R"(<node name="{}" contentVersion="{}"{}><components>{}</components><children>{}</children></node>)", name, kContentVersion, attributes, components, children));
            }

            void WriteBadge(const Badge& badge) const {
                WriteNodeFile("Badge", badge.attributes, Format(R"(<component type="TransformComponent" x="{}"/>{})", badge.x, badge.components), badge.children);
            }

            void WriteLeaf(float x) const {
                WriteNodeFile("Leaf", "", Format(R"(<component type="TransformComponent" x="{}"/>)", x), "");
            }

            void WritePanel(float x) const {
                WriteNodeFile("Panel", "", Format(R"(<component type="TransformComponent" x="{}"/>)", x), kPanelChildren);
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            bool Has(StringView name) const {
                return FindNodeBelow(_scene->GetRootNode(), name) != nullptr;
            }

            SceneNode& Child(StringView parent, StringView name) const {
                return Require(FindNodeBelow(Node(parent), name));
            }

            static TransformComponent& TransformOf(const SceneNode& node) {
                return Require(node.GetComponent<TransformComponent>());
            }

            static float XOf(const SceneNode& node) {
                return TransformOf(node).GetPosition2D().x;
            }

            static uint8_t RedOf(const SceneNode& node) {
                return Require(node.GetComponent<QuadRendererComponent>())._color.r;
            }

            /// Writes the scene into @p document, loaded with kSceneConfig, as a save through the images does; false when it is refused
            bool TryWrite(XmlDocument& document) {
                EXPECT_TRUE(document.LoadFromString(kSceneConfig));
                const NodeFileLoader loader = _images.MakeLoader();
                const AuthoredView authored(*_scene);
                return WriteSceneToConfig(document.GetRoot().GetPugiNode(), *_scene, &loader);
            }

            /// The scene document as a save through the images writes it now
            String Written() {
                XmlDocument document;
                EXPECT_TRUE(TryWrite(document));
                return XmlFieldDiff::CompactText(document.GetRoot().GetPugiNode());
            }

            /// Makes the Panel file nest, as `Inner`, a reference whose override the file of nodes/Late refuses until RepairLate()
            void WritePanelWithRefusedReference() const {
                WriteNodeFile("Late", "", R"(<component type="TransformComponent"/>)", "");
                WriteNodeFile("Panel", "", R"(<component type="TransformComponent"/>)" + String(kRect),
                              R"(<node ref="nodes/Late" name="Inner"><components><component type="RectComponent" width="7"/></components></node>)");
            }

            void RepairLate() const {
                WriteNodeFile("Late", "", R"(<component type="TransformComponent"/>)" + String(kRect), "");
            }

            /// Makes the Panel file nest a reference to nodes/Gone, with @p x as its own position
            void WritePanelWithGone(float x) const {
                WriteNodeFile("Panel", "", Format(R"(<component type="TransformComponent" x="{}"/>)", x), Format("{}{}", kPanelChildren, R"(<node ref="nodes/Gone"/>)"));
            }

            void WriteGone(float x) const {
                WriteNodeFile("Gone", "", Format(R"(<component type="TransformComponent" x="{}"/>)", x), "");
            }

            /// The scene was built while nodes/Gone was missing. Use through ASSERT_NO_FATAL_FAILURE
            void LoadSceneWithoutGone() {
                WritePanelWithGone(0.0f);
                _sync.Apply();
                ASSERT_NO_FATAL_FAILURE(LoadScene());
                ASSERT_FALSE(Has("Gone"));
            }

            /// A save is refused, or the scene has the node: it never writes the node as one the user removed
            void ExpectGoneIsNotSavedAsRemoved() {
                XmlDocument document;
                EXPECT_TRUE(!TryWrite(document) || Has("Gone"));
                EXPECT_EQ(XmlFieldDiff::CompactText(document.GetRoot().GetPugiNode()).find("children[Gone]"), String::npos);
            }

            /// The reference of the top level node @p name in the scene document a save writes now
            pugi::xml_node SavedReference(XmlDocument& document, const char* name) {
                EXPECT_TRUE(document.LoadFromString(Written()));
                return document.GetRoot().GetPugiNode().child("scenes").child("scene").child("nodes").find_child_by_attribute("node", "name", name);
            }

            /// An edit of a person, as a step of the history
            void EditX(SceneNode& node, float x) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                SceneEditCapture capture;
                IComponent* const edited[] = {&TransformOf(node)};
                history.BeginEdit(*_scene, capture, edited);
                TransformOf(node).SetPosition2D({x, 0.0f});
                EXPECT_TRUE(history.CommitEdit(*_scene, capture, "Move"));
            }

            Path _folder;
            FileSystem _fileSystem;
            NodeFileImages _images{_fileSystem};
            NodeFileSync _sync{_images};
            XmlDocument _config;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
        };

        TEST_F(NodeFileSyncTest, AChangedFieldReachesEveryInstanceAndEachKeepsItsOwnDifference) {
            EXPECT_EQ(_sync.Apply(), 0u);
            const SceneNode* const panel = &Node("Panel");
            const SceneNode* const holder = &Node("Holder");

            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);

            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(XOf(Node("Two")), kNewX);
            EXPECT_EQ(RedOf(Node("One")), kBadgeRed);
            EXPECT_EQ(RedOf(Node("Two")), kTwoRed);
            EXPECT_EQ(XOf(Child("Holder", "Below")), kNewX);
            // What does not use the file is left alone
            EXPECT_EQ(&Node("Panel"), panel);
            EXPECT_EQ(&Node("Holder"), holder);
            EXPECT_EQ(_sync.Apply(), 0u);
        }

        TEST_F(NodeFileSyncTest, ComponentsAndChildrenTheFileGainsAndLosesFollowAndTheInstancesOwnStay) {
            WriteBadge({.components = Format("{}{}{}", kQuad, kClip, kClickable), .children = kStar});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);

            EXPECT_FALSE(Node("One").GetComponent<RectComponent>());
            EXPECT_TRUE(Node("One").GetComponent<ClickableComponent>());
            EXPECT_TRUE(Node("One").GetComponent<ClipRectComponent>());
            EXPECT_EQ(FindNodeBelow(Node("One"), "Dot"), nullptr);
            EXPECT_NE(FindNodeBelow(Node("One"), "Star"), nullptr);

            EXPECT_FALSE(Node("Three").GetComponent<ClipRectComponent>());
            EXPECT_TRUE(Node("Three").GetComponent<ClickableComponent>());
            EXPECT_NE(FindNodeBelow(Node("Three"), "Star"), nullptr);
            EXPECT_EQ(Child("Three", "Added").GetSourceRef(), "nodes/Leaf"_intern);
        }

        TEST_F(NodeFileSyncTest, AnInstanceTheNewFilesWouldComposePastTheDepthLimitKeepsItsValues) {
            const SceneNode* const panel = &Node("Panel");
            // Each file is within the limit of its own, the two composed are not
            WriteNodeFile("Panel", "", R"(<component type="TransformComponent"/>)", NodeChain(100, R"(<node ref="nodes/Leaf"/>)"));
            WriteNodeFile("Leaf", "", R"(<component type="TransformComponent"/>)", NodeChain(40));

            Vector<String> kept;
            _sync.Apply(&kept);

            EXPECT_EQ(&Node("Panel"), panel);
            EXPECT_TRUE(Has("Inner"));
            ASSERT_EQ(kept.size(), 1u);
            EXPECT_NE(kept.front().find("size or nesting limit"), String::npos) << kept.front().c_str();
        }

        TEST_F(NodeFileSyncTest, ANestedFileReachesTheInstancesThatHoldIt) {
            const SceneNode* const one = &Node("One");

            WriteLeaf(kNewX);
            EXPECT_EQ(_sync.Apply(), 2u);

            EXPECT_EQ(XOf(Child("Panel", "Inner")), kNewX);
            EXPECT_EQ(TransformOf(Child("Panel", "Inner")).GetPosition2D().y, kInnerY);
            EXPECT_EQ(XOf(Child("Three", "Added")), kNewX);
            EXPECT_EQ(&Node("One"), one);
        }

        TEST_F(NodeFileSyncTest, AnInstanceThatOverridesAComponentTheNewFileLacksKeepsItsValues) {
            const SceneNode* const two = &Node("Two");
            LogRecorder log;

            WriteBadge({.x = kNewX, .components = Format("{}{}", kRect, kClip)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances - 1);
            LogEvent::Flush();

            EXPECT_EQ(&Node("Two"), two);
            EXPECT_EQ(RedOf(Node("Two")), kTwoRed);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
            EXPECT_FALSE(Node("One").GetComponent<QuadRendererComponent>());
            EXPECT_EQ(log.Count(LogLevel::Warning, {"'Two'", "keeps its values"}), 1u);
        }

        TEST_F(NodeFileSyncTest, AnInstanceKeepsItsOverrideWhenTheFileGetsBackTheComponentItLost) {
            WriteBadge({.x = kNewX, .components = Format("{}{}", kRect, kClip)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances - 1);
            const SceneNode* const two = &Node("Two");
            LogRecorder log;

            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances - 1);
            LogEvent::Flush();

            EXPECT_EQ(&Node("Two"), two);
            EXPECT_EQ(RedOf(Node("Two")), kTwoRed);
            EXPECT_EQ(RedOf(Node("One")), kBadgeRed);
            EXPECT_EQ(log.Count(LogLevel::Warning, {"'Two'", "keeps its values"}), 1u);
            XmlDocument saved;
            const pugi::xml_node components = SavedReference(saved, "Two").child("components");
            EXPECT_EQ(components.find_child_by_attribute("component", "type", "QuadRendererComponent").child("color").attribute("r").as_uint(), kTwoRed);
        }

        TEST_F(NodeFileSyncTest, AnInstanceKeepsAChildItOverridesWhenItsFileLosesItAndGetsItBack) {
            TransformOf(Child("Two", "Dot")).SetPosition2D({kPersonX, 0.0f});
            const SceneNode* const two = &Node("Two");
            LogRecorder log;

            WriteBadge({.x = kNewX, .children = ""});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances - 1);
            EXPECT_EQ(&Node("Two"), two);
            EXPECT_EQ(XOf(Child("Two", "Dot")), kPersonX);
            EXPECT_EQ(FindNodeBelow(Node("One"), "Dot"), nullptr);

            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances - 1);
            LogEvent::Flush();
            EXPECT_EQ(&Node("Two"), two);
            EXPECT_EQ(XOf(Child("Two", "Dot")), kPersonX);
            EXPECT_EQ(log.Count(LogLevel::Warning, {"'Two'", "keeps its values"}), 2u);
            XmlDocument saved;
            const pugi::xml_node patch = SavedReference(saved, "Two").find_child_by_attribute("patch-set", "at-path", "children[Dot].components[type=TransformComponent]");
            EXPECT_EQ(patch.attribute("x").as_float(), kPersonX);

            // The file has a place for everything again, so the instance follows it
            WriteBadge({.x = kNewX, .children = Format("{}{}", kDot, kStar)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            EXPECT_EQ(XOf(Child("Two", "Dot")), kPersonX);
            EXPECT_NE(FindNodeBelow(Node("Two"), "Star"), nullptr);
        }

        TEST_F(NodeFileSyncTest, AFileThatGainsWhatAnInstanceAddedLeavesItAloneWithoutAKeptValuesWarning) {
            const SceneNode* const three = &Node("Three");
            LogRecorder log;

            WriteBadge({.children = Format(R"({}<node ref="nodes/Leaf" name="Added"/>)", kDot)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances - 1);
            LogEvent::Flush();

            EXPECT_EQ(&Node("Three"), three);
            EXPECT_EQ(log.Count(LogLevel::Warning, {"keeps its values"}), 0u);
        }

        TEST_F(NodeFileSyncTest, AnInstanceThatWouldLoseANestedInstanceKeepsItsValues) {
            const SceneNode* const panel = &Node("Panel");
            LogRecorder log;

            // The Panel file overrides the transform of the Leaf it nests, so without one that reference is dropped
            WriteNodeFile("Leaf", "", "", "");
            EXPECT_EQ(_sync.Apply(), 1u);
            LogEvent::Flush();

            EXPECT_EQ(&Node("Panel"), panel);
            EXPECT_EQ(XOf(Child("Panel", "Inner")), kLeafX);
            EXPECT_FALSE(Child("Three", "Added").GetComponent<TransformComponent>());
            EXPECT_NE(log.Find(LogLevel::Warning, {"'Panel'", "keeps its values", "nested instance"}), nullptr);
        }

        TEST_F(NodeFileSyncTest, APatchWhoseTargetTheFileLostWarnsAsALoadDoes) {
            LogRecorder log;

            WriteBadge({.x = kNewX, .components = Format("{}{}", kRect, kQuad)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            LogEvent::Flush();

            EXPECT_EQ(XOf(Node("Three")), kNewX);
            EXPECT_NE(log.Find(LogLevel::Warning, {"'Three'", "ClipRectComponent", "skipped"}), nullptr);
        }

        TEST_F(NodeFileSyncTest, AFileThatStopsLoadingChangesNothingAndAppliesOnceItIsGood) {
            LogRecorder log;

            WriteFile(NodeFile("Badge"), "<node name=");
            EXPECT_EQ(_sync.Apply(), 0u);
            EXPECT_EQ(_sync.Apply(), 0u);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"nodes/Badge", "no longer loads"}), 1u);
            EXPECT_EQ(XOf(Node("One")), kBadgeX);

            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            EXPECT_EQ(XOf(Node("One")), kNewX);
        }

        TEST_F(NodeFileSyncTest, TheNewNodesHaveTheRuntimeIdsAndEditorFlagsOfTheOldOnes) {
            Node("One").SetEditorFlags(EditorFlags::Hidden);
            Child("One", "Dot").SetEditorFlags(EditorFlags::Locked);
            const uint64_t one = Node("One").GetRuntimeId();
            const uint64_t dot = Child("One", "Dot").GetRuntimeId();
            const uint64_t below = Child("Holder", "Below").GetRuntimeId();
            const SceneNode* const old = &Node("One");

            WriteBadge({.x = kNewX, .children = Format("{}{}", kStar, kDot)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);

            EXPECT_NE(&Node("One"), old);
            EXPECT_EQ(Node("One").GetRuntimeId(), one);
            EXPECT_EQ(Node("One").GetEditorFlags(), EditorFlags::Hidden);
            EXPECT_FALSE(Node("One").IsGenerated());
            EXPECT_EQ(Child("One", "Dot").GetRuntimeId(), dot);
            EXPECT_EQ(Child("One", "Dot").GetEditorFlags(), EditorFlags::Locked);
            EXPECT_NE(Child("One", "Star").GetRuntimeId(), dot);
            EXPECT_EQ(Child("Holder", "Below").GetRuntimeId(), below);
            // The order of the nodes is that of the scene as it was
            const auto& nodes = _scene->GetRootNode().GetChildren();
            ASSERT_EQ(nodes.size(), 5u);
            EXPECT_EQ(nodes[0]->GetName(), "One"_intern);
            EXPECT_EQ(nodes[1]->GetName(), "Two"_intern);
            EXPECT_EQ(nodes[2]->GetName(), "Three"_intern);
            EXPECT_EQ(nodes[3]->GetName(), "Panel"_intern);
        }

        TEST_F(NodeFileSyncTest, AChangeThatReplacesNothingKeepsTheStepsOfTheHistory) {
            // As the editor's own save of a value into the only instance of a file: the live node holds what the file gets
            EditX(Node("Panel"), kPersonX);
            const uint64_t version = _images.GetVersion();

            WritePanel(kPersonX);
            EXPECT_EQ(_sync.Apply(), 0u);

            EXPECT_NE(_images.GetVersion(), version);
            EXPECT_EQ(CoreManager::GetSceneEditHistory().GetSteps().GetStepCount(), 1u);
            EXPECT_TRUE(CoreManager::GetSceneEditHistory().IsDirty());
        }

        // An override the node file caught up with follows its next change, while the scene file goes on saying it
        TEST_F(NodeFileSyncTest, ASceneWhoseFileKeepsAnOverrideTheInstanceNoLongerHoldsCountsAsUnsaved) {
            const SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            NoteSceneSources(*_manager, _config.GetRoot().GetPugiNode());

            WriteBadge({.components = Format("{}{}{}", kRect, kTwoRedQuad, kClip)});
            ASSERT_EQ(_sync.Apply(), kBadgeInstances - 1);  // Two says that red itself
            EXPECT_FALSE(history.IsDirty(*_scene));

            WriteBadge({.components = Format("{}{}{}", kRect, kRedQuad, kClip)});
            ASSERT_EQ(_sync.Apply(), kBadgeInstances);
            ASSERT_EQ(RedOf(Node("Two")), kNewRed);
            EXPECT_TRUE(history.IsDirty(*_scene));
        }

        TEST_F(NodeFileSyncTest, AnUndoDoesNotReachASavedPointWhoseFileHasComeToMeanSomethingElse) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            NoteSceneSources(*_manager, _config.GetRoot().GetPugiNode());
            EditX(Node("Panel"), kPersonX);

            WritePanel(kPersonX);
            ASSERT_EQ(_sync.Apply(), 0u);
            static_cast<void>(history.Undo(*_scene));

            ASSERT_NE(XOf(Node("Panel")), kPersonX);
            EXPECT_TRUE(history.IsDirty(*_scene));
        }

        TEST_F(NodeFileSyncTest, AReplacementDropsTheStepsAndKeepsTheUnsavedMark) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            EditX(Node("Holder"), kPersonX);

            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
            EXPECT_TRUE(history.IsDirty());

            history.MarkSaved();
            EditX(Node("Holder"), kDrawnX);
            history.MarkSaved();
            WriteBadge({});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            EXPECT_EQ(history.GetSteps().GetStepCount(), 0u);
            EXPECT_FALSE(history.IsDirty());
        }

        TEST_F(NodeFileSyncTest, APlayTakesEveryChangeAndItsStopGivesTheEditedScenesTheLatestWithNoOverride) {
            const String untouched = Written();
            const RestoreRecorder told;
            PlaySession& session = CoreManager::GetPlaySession();
            session.Play(false);
            TransformOf(Node("One")).SetPosition2D({kPersonX, 0.0f});

            WriteBadge({.x = kNewX});
            _sync.Request();
            _sync.Update();

            EXPECT_EQ(XOf(Node("One")), kPersonX) << "what the app changed is its own difference";
            EXPECT_EQ(XOf(Node("Two")), kNewX);
            EXPECT_EQ(told.dropped, 1);
            EXPECT_EQ(told.restored, 1);

            WriteBadge({.x = kNewX, .components = Format("{}{}{}{}", kRect, kQuad, kClip, kClickable)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            EXPECT_TRUE(Node("Two").GetComponent<ClickableComponent>());

            session.Stop();
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
            EXPECT_FALSE(Node("Two").GetComponent<ClickableComponent>());
            EXPECT_EQ(Written(), untouched);

            _sync.Update();
            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(XOf(Node("Two")), kNewX);
            EXPECT_TRUE(Node("Two").GetComponent<ClickableComponent>());
            EXPECT_EQ(Written(), untouched);
        }

        TEST_F(NodeFileSyncTest, ARestartOfTheRunTakesTheFilesThatChangedIntoTheScenesOfItsStart) {
            const String untouched = Written();
            PlaySession& session = CoreManager::GetPlaySession();
            session.Play(false);
            const SceneStateSnapshot runStart = SceneStateSnapshot::Capture(*_manager);
            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);

            session.RestartRun(runStart);
            _sync.Update();

            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(Written(), untouched);
            session.Stop();
            _sync.Update();
            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(Written(), untouched);
        }

        TEST_F(NodeFileSyncTest, AChangeRevertedDuringAPlayLeavesTheRestoredScenesAsTheyWere) {
            const String untouched = Written();
            PlaySession& session = CoreManager::GetPlaySession();
            session.Play(false);
            WriteBadge({.x = kNewX});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);
            WriteBadge({});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);

            session.Stop();
            const SceneNode* const one = &Node("One");
            _sync.Update();

            EXPECT_EQ(&Node("One"), one);
            EXPECT_EQ(XOf(Node("One")), kBadgeX);
            EXPECT_EQ(Written(), untouched);
        }

        TEST_F(NodeFileSyncTest, AFileTakenInDuringAPlayWithNothingToReplaceStillReachesTheRestoredScenes) {
            const String untouched = Written();
            PlaySession& session = CoreManager::GetPlaySession();
            session.Play(false);
            // The app has moved the only instance of the file to where the file goes
            TransformOf(Node("Panel")).SetPosition2D({kPersonX, 0.0f});
            WritePanel(kPersonX);
            EXPECT_EQ(_sync.Apply(), 0u);

            session.Stop();
            EXPECT_EQ(XOf(Node("Panel")), 0.0f);
            _sync.Update();

            EXPECT_EQ(XOf(Node("Panel")), kPersonX);
            EXPECT_EQ(Written(), untouched);
        }

        TEST_F(NodeFileSyncTest, ASessionNeverPutToEditAppliesToo) {
            CoreManager::GetPlaySession().Reset();
            WriteBadge({.x = kNewX});

            _sync.Request();
            _sync.Update();

            EXPECT_EQ(XOf(Node("One")), kNewX);
        }

        TEST_F(NodeFileSyncTest, ABrokenFileInAPlayChangesNothing) {
            const RestoreRecorder told;
            CoreManager::GetPlaySession().Play(false);
            const SceneNode* const one = &Node("One");

            WriteFile(NodeFile("Badge"), "<node name=");
            EXPECT_EQ(_sync.Apply(), 0u);

            EXPECT_EQ(&Node("One"), one);
            EXPECT_EQ(told.dropped, 0);
        }

        TEST_F(NodeFileSyncTest, ARestoreOfTheScenesAChangedConfigAndAWatchedFileAreTakenInByTheNextUpdate) {
            // Nothing asked for a look
            WriteBadge({.x = kNewX});
            _sync.Update();
            EXPECT_EQ(XOf(Node("One")), kBadgeX);

            ConfigEvents::ConfigChangedEvent::Emit(ConfigNames::scene);
            _sync.Update();
            EXPECT_EQ(XOf(Node("One")), kNewX);

            CoreManager::GetPlaySession().Play(true);
            WriteBadge({});
            CoreManager::GetPlaySession().Stop();
            _sync.Update();
            EXPECT_EQ(XOf(Node("One")), kBadgeX);

            FileWatcher watcher(_fileSystem);
            const auto backend = New<FakeFileWatchBackend>();
            watcher.Start(IntrusivePtr<IFileWatchBackend>(backend));
            _sync.StartWatching(watcher);
            WriteBadge({.x = kNewX});
            backend->Emit(NodeFile("Badge"));
            watcher.Update(0.0);
            watcher.Update(kFileWatchSettleSeconds * 2.0);
            _sync.Update();
            EXPECT_EQ(XOf(Node("One")), kNewX);
            _sync.StopWatching();
            watcher.Stop();
        }

        TEST_F(NodeFileSyncTest, AnInstanceDroppedAheadOfTheApplyIsMadeFromTheImageAndTakesTheChangeWithTheOthers) {
            WriteBadge({.components = Format("{}{}{}", kRect, kRedQuad, kClip)});

            const NodeFileLoader loader = _images.MakeLoader();
            const auto added = AddSceneNodeOfAsset(*_scene, {AssetKind::Node, "config/nodes/Badge.xml"_intern, Vec2{}, Vec2{}}, loader);
            ASSERT_TRUE(added.has_value()) << added.error().c_str();
            EXPECT_EQ(RedOf(**added), kBadgeRed);

            EXPECT_GT(_sync.Apply(), 0u);
            EXPECT_EQ(RedOf(Node("Badge")), kNewRed);
        }

        TEST_F(NodeFileSyncTest, WhatADrawWroteIsNotCarriedIntoTheNewInstance) {
            DrawWriteLedger& drawn = CoreManager::GetDrawWriteLedger();
            drawn.BeginDraw(*_scene);
            TransformOf(Node("One")).SetPosition2D({kDrawnX, 0.0f});
            drawn.EndDraw(*_scene);

            WriteBadge({.components = Format("{}{}", kQuad, kClip)});
            EXPECT_EQ(_sync.Apply(), kBadgeInstances);

            EXPECT_EQ(XOf(Node("One")), kBadgeX);
            const AuthoredView authored(*_scene);
            EXPECT_EQ(XOf(Node("One")), kBadgeX);
        }

        TEST_F(NodeFileSyncTest, ASaveIsRefusedOnceAReferenceThatAChangedFileGainedLoads) {
            WriteNodeFile("Panel", "", R"(<component type="TransformComponent"/>)", Format("{}{}", kPanelChildren, R"(<node ref="nodes/Gone"/>)"));
            EXPECT_EQ(_sync.Apply(), 0u);
            static_cast<void>(Written());

            // A file that never loaded has no image, so no apply follows
            WriteNodeFile("Gone", "", R"(<component type="TransformComponent"/>)", "");
            EXPECT_EQ(_sync.Apply(), 0u);
            XmlDocument document;
            EXPECT_FALSE(TryWrite(document));
            EXPECT_EQ(XmlFieldDiff::CompactText(document.GetRoot().GetPugiNode()), XmlFieldDiff::CompactText(_config.GetRoot().GetPugiNode()));
        }

        TEST_F(NodeFileSyncTest, ASceneIsSavedAgainOnceTheApplyBringsWhatItWasBuiltWithout) {
            WritePanelWithRefusedReference();
            _sync.Apply();
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            ASSERT_FALSE(Has("Inner"));

            RepairLate();
            ASSERT_EQ(_sync.Apply(), 1u);

            EXPECT_TRUE(Has("Inner"));
            static_cast<void>(Written());
        }

        TEST_F(NodeFileSyncTest, ASaveStaysRefusedWhileAnInstanceThatKeepsItsValuesLacksAReference) {
            WritePanelWithRefusedReference();
            _sync.Apply();
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            const NodeFileLoader loader = _images.MakeLoader();
            const auto added = AddSceneNodeOfAsset(*_scene, {AssetKind::Node, "config/nodes/Panel.xml"_intern, Vec2{}, Vec2{}}, loader);
            ASSERT_TRUE(added.has_value()) << added.error().c_str();
            // No reference can say another order of the components, so this one cannot take a new file
            const IntrusivePtr<TransformComponent> transform = (*added)->GetComponent<TransformComponent>();
            (*added)->RemoveComponent("TransformComponent"_intern);
            (*added)->AddComponent(transform);

            RepairLate();
            ASSERT_EQ(_sync.Apply(), 1u);

            XmlDocument document;
            EXPECT_FALSE(TryWrite(document));
        }

        TEST_F(NodeFileSyncTest, AFileThatAppearedIsNotSavedAsRemovedOnceAnotherChangeIsTakenIn) {
            ASSERT_NO_FATAL_FAILURE(LoadSceneWithoutGone());
            WriteGone(0.0f);
            XmlDocument document;
            EXPECT_FALSE(TryWrite(document));

            WritePanelWithGone(kNewX);
            _sync.Apply();

            ExpectGoneIsNotSavedAsRemoved();
        }

        TEST_F(NodeFileSyncTest, AFileThatAppearedTogetherWithAnotherChangeIsNotSavedAsRemoved) {
            ASSERT_NO_FATAL_FAILURE(LoadSceneWithoutGone());
            WriteGone(0.0f);
            WritePanelWithGone(kNewX);
            _sync.Apply();

            ExpectGoneIsNotSavedAsRemoved();
        }

        TEST_F(NodeFileSyncTest, AFileThatAppearedAndChangedAgainIsNotSavedAsRemoved) {
            ASSERT_NO_FATAL_FAILURE(LoadSceneWithoutGone());
            WriteGone(0.0f);
            XmlDocument document;
            EXPECT_FALSE(TryWrite(document));

            WriteGone(kNewX);
            _sync.Apply();

            ExpectGoneIsNotSavedAsRemoved();
        }

        TEST_F(NodeFileSyncTest, ASaveBeforeAndAfterTheApplyWritesTheSameScene) {
            const String untouched = Written();

            WriteBadge({.x = kNewX, .components = Format("{}{}{}{}", kRect, kQuad, kClip, kClickable), .children = Format("{}{}", kDot, kStar)});
            WriteLeaf(kNewX);
            const String before = Written();
            EXPECT_GT(_sync.Apply(), 0u);

            EXPECT_EQ(before, untouched);
            EXPECT_EQ(Written(), before);
        }

    }  // namespace

}  // namespace BECore::Tests
