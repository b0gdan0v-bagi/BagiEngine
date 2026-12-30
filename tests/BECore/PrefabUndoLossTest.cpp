// Undo around prefabs keeps what a person did: an undo of an apply, a step held across a change of a node file, a revert and a rename.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/Utils/FunctionRef.h>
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

        // One and Two are instances of one file, Two below an inline node; every other file has one instance
        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Badge" name="One"/>
  <node name="Holder"><components><component type="TransformComponent"/></components><children><node ref="nodes/Badge" name="Two"/></children></node>
  <node ref="nodes/Panel" name="Panel"/>
  <node ref="nodes/Solo" name="Solo"/>
  <node ref="nodes/Screen" name="Hud"/>
</nodes></scene></scenes></SceneManager>)";

        constexpr const char* kBadgeBody = R"(<components>
  <component type="TransformComponent" x="10"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
</components>
<children><node name="Dot"/></children>)";

        constexpr const char* kSoloBody = R"(<components><component type="TransformComponent" x="10"/></components>)";

        constexpr const char* kScreenBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Plate" width="{}" height="100"/>
  <element type="UIElement" name="Seat" width="10" height="10"/>
</elements></component></components>)";

        /// The Panel file: an inline child with a tint of its own
        String PanelBody(float x, int32_t red) {
            return Format(R"(<components><component type="TransformComponent" x="{}"/></components>
<children><node name="Inner"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"><color r="{}" g="2" b="3" a="255"/></component></components></node></children>)",
                          x, red);
        }

        constexpr float kPlateWidth = 200.0f;
        constexpr float kNewPlateWidth = 300.0f;
        constexpr float kDrawnX = 90.0f;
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
                WriteNodeFile("Panel", PanelBody(0.0f, 1));
                WriteNodeFile("Solo", kSoloBody);
                WriteNodeFile("Screen", Format(kScreenBody, kPlateWidth));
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

            /// A second instance of the node file @p ref, added as a person adds one
            void AddInstance(const char* ref, const char* name) {
                pugi::xml_document reference;
                pugi::xml_node element = reference.append_child("node");
                element.append_attribute("ref").set_value(ref);
                element.append_attribute("name").set_value(name);
                const NodeFileLoader loader = _images.MakeLoader();
                SceneNode& added = Require(_scene->InstantiateNode(element, loader, nullptr));
                added.SetGenerated(false);
                ASSERT_TRUE(History().RecordAddedNode(*_scene, added));
            }

            /// An edit of the canvas of the node @p name, as a step of the history
            void EditCanvas(StringView name, FunctionRef<void(UICanvasComponent&)> edit) {
                UICanvasComponent& canvas = Require(Node(name).GetComponent<UICanvasComponent>());
                SceneEditCapture capture;
                IComponent* const components[] = {&canvas};
                History().BeginEdit(*_scene, capture, components);
                edit(canvas);
                EXPECT_TRUE(History().CommitEdit(*_scene, capture, "Edit"));
            }

            /// The scene document as a save writes it now
            String Written() {
                XmlDocument document;
                EXPECT_TRUE(document.LoadFromString(kSceneConfig));
                const NodeFileLoader loader = _images.MakeLoader();
                const AuthoredView authored(*_scene);
                EXPECT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), *_scene, &loader));
                return XmlFieldDiff::CompactText(document.GetRoot().GetPugiNode());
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

            /// An element added to the canvas of the node @p name as the inspector adds one
            void AddElement(StringView node, StringView name) {
                InsertElement(node, Format(R"(<element type="UIElement" name="{}" width="5" height="5"/>)", name));
            }

            void InsertElement(StringView node, StringView xml) {
                XmlDocument data;
                ASSERT_TRUE(data.LoadFromString(xml));
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromXmlNode(data.GetRoot()));
                UICanvasComponent& canvas = Require(Node(node).GetComponent<UICanvasComponent>());
                ASSERT_TRUE(History().InsertLoadedListElement(*_scene, canvas, "elements", {}, reader).has_value());
            }

            static bool Has(const String& text, StringView part) {
                return text.find(part.data(), 0, part.size()) != String::npos;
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

        // Two held on its own what the apply put into the file: following the file back would take that away
        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsWhatAnotherInstanceOverrodeTheSameWay) {
            for (const char* const name : {"One", "Two"}) {
                Move(Node(name), kAppliedX);
                ASSERT_TRUE(History().RemoveNode(*_scene, Require(FindNodeBelow(Node(name), "Dot"))));
            }
            const String before = Written();
            PrefabApplyResult applied = Apply(Node("One"));
            ASSERT_EQ(applied.applied, 2u) << "x and the removal of the child";

            EXPECT_TRUE(Undo(applied).error.empty());

            EXPECT_EQ(Written(), before);
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsThatOfAnInstanceChangedSinceToo) {
            Move(Node("One"), kAppliedX);
            Move(Node("Two"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("One"));
            Move(Node("Two"), kAppliedX, kLaterX);

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(Mentions(undone.notes, "'Two' was changed after the apply"));
            EXPECT_EQ(XOf(Node("Two")), kAppliedX);
            EXPECT_EQ(YOf(Node("Two")), kLaterX);
        }

        // Two keeps its x by itself and follows the y of the same apply
        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsAnOverrideOfAnInstanceThatFollowedAndWasChangedSince) {
            Move(Node("One"), kAppliedX, kLaterX);
            Move(Node("Two"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("One"));
            const uint64_t two = Node("Two").GetRuntimeId();
            ASSERT_TRUE(History().RemoveNode(*_scene, Require(FindNodeBelow(Node("Two"), "Dot"))));

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_EQ(XOf(Node("Two")), kAppliedX);
            EXPECT_EQ(YOf(Node("Two")), 0.0f);
            EXPECT_EQ(FindNodeBelow(Node("Two"), "Dot"), nullptr);
            EXPECT_EQ(Node("Two").GetRuntimeId(), two);
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyTakesBackWhatItAddedToAnInstanceChangedSince) {
            Move(Node("One"), kAppliedX);
            ASSERT_TRUE(History().AddNode(*_scene, "Star"_intern, &Node("One")));
            Move(Node("Two"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("One"));
            ASSERT_NE(FindNodeBelow(Node("Two"), "Star"), nullptr);
            ASSERT_TRUE(History().AddNode(*_scene, "Flag"_intern, &Node("Two")));

            EXPECT_TRUE(Undo(applied).error.empty());

            EXPECT_EQ(FindNodeBelow(Node("Two"), "Star"), nullptr);
            EXPECT_NE(FindNodeBelow(Node("Two"), "Flag"), nullptr);
            EXPECT_NE(FindNodeBelow(Node("Two"), "Dot"), nullptr);
            EXPECT_EQ(XOf(Node("Two")), kAppliedX);
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsAnOverrideOnAChildOfAnInstanceChangedSince) {
            AddInstance("nodes/Panel", "Copy");
            const auto inner = [this](StringView panel) -> SceneNode& { return Require(FindNodeBelow(Node(panel), "Inner")); };
            Move(inner("Panel"), kAppliedX, kLaterX);
            Move(inner("Copy"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("Panel"));
            ASSERT_TRUE(History().RemoveComponent(*_scene, inner("Copy"), "QuadRendererComponent"));

            EXPECT_TRUE(Undo(applied).error.empty());

            EXPECT_EQ(XOf(inner("Copy")), kAppliedX);
            EXPECT_EQ(YOf(inner("Copy")), 0.0f);
            EXPECT_EQ(inner("Copy").GetComponent<QuadRendererComponent>(), nullptr);
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsAnOverrideOfACanvasElementOfAnInstanceChangedSince) {
            AddInstance("nodes/Screen", "Copy");
            const auto seat = [](UICanvasComponent& canvas) -> UIElement& { return *At(canvas.GetRoot().children, 1); };
            EditCanvas("Hud", [&](UICanvasComponent& canvas) {
                At(canvas.GetRoot().children, 0)->opacity = 0.5f;
                seat(canvas).opacity = 0.5f;
            });
            EditCanvas("Copy", [](UICanvasComponent& canvas) { At(canvas.GetRoot().children, 0)->opacity = 0.5f; });
            PrefabApplyResult applied = Apply(Node("Hud"));
            ASSERT_EQ(applied.applied, 2u);
            EditCanvas("Copy", [&](UICanvasComponent& canvas) { seat(canvas).blocksInput = true; });
            // Plate goes behind Seat, as a person moves one: out and in again
            ASSERT_TRUE(History().RemoveListElement(*_scene, Require(Node("Copy").GetComponent<UICanvasComponent>()), "elements", 0).has_value());
            InsertElement("Copy", R"(<element type="UIElement" name="Plate" width="200" height="100" opacity="0.5"/>)");

            EXPECT_TRUE(Undo(applied).error.empty());

            UICanvasComponent& copy = Require(Node("Copy").GetComponent<UICanvasComponent>());
            const UIElement& first = *At(copy.GetRoot().children, 0);
            EXPECT_EQ(first.name, "Seat"_intern);
            EXPECT_EQ(first.opacity, 1.0f);
            EXPECT_TRUE(first.blocksInput);
            EXPECT_EQ(At(copy.GetRoot().children, 1)->opacity, 0.5f);
        }

        // An instance added below another one: the apply writes its file, and writes into the outer file a reference to it
        TEST_F(PrefabUndoLossTest, AnApplyIntoAFileAndTheFileThatComesToNestItIsTakenBack) {
            WriteNodeFile("Outer", R"(<components><component type="TransformComponent" x="10"/></components>)");
            const NodeFileLoader loader = _images.MakeLoader();
            const auto add = [this, &loader](SceneNode& parent, const char* ref) -> SceneNode& {
                pugi::xml_document reference;
                pugi::xml_node element = reference.append_child("node");
                element.append_attribute("ref").set_value(ref);
                SceneNode& added = Require(_scene->InstantiateNode(element, loader, &parent));
                added.SetGenerated(false);
                EXPECT_TRUE(History().RecordAddedNode(*_scene, added));
                return added;
            };
            SceneNode& outer = add(_scene->GetRootNode(), "nodes/Outer");
            Move(add(outer, "nodes/Solo"), kAppliedX);
            const String outerText = Text("Outer");
            const String soloText = Text("Solo");
            PrefabApplyResult applied = Apply(outer);
            ASSERT_EQ(applied.files.size(), 2u);

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_EQ(Text("Outer"), outerText);
            EXPECT_EQ(Text("Solo"), soloText);
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfAnApplyKeepsAnInstanceWhoseChildWasSwappedForAnEqualOne) {
            Move(Node("One"), kAppliedX);
            PrefabApplyResult applied = Apply(Node("One"));
            SceneNode& moved = Require(FindNodeBelow(Node("One"), "Dot"));
            const uint64_t movedId = moved.GetRuntimeId();
            ASSERT_TRUE(History().MoveNode(*_scene, moved, nullptr));
            ASSERT_TRUE(History().AddNode(*_scene, "Dot"_intern, &Node("One")));

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_TRUE(Mentions(undone.notes, "'One' was changed after the apply"));
            EXPECT_NE(Require(FindNodeBelow(Node("One"), "Dot")).GetRuntimeId(), movedId) << "two nodes of one id";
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

        TEST_F(PrefabUndoLossTest, AnUndoOfADeletionBringsNothingBackFromANodeFileThatChanged) {
            const String untouched = Written();
            ASSERT_TRUE(History().RemoveNode(*_scene, Node("Solo")));
            WriteNodeFile("Solo", R"(<components><component type="TransformComponent" x="50"/></components>)");
            EXPECT_EQ(_sync.Apply(), 0u);
            const String deleted = Written();

            EXPECT_EQ(History().Undo(*_scene), EditResult::NothingToDo);

            EXPECT_EQ(Written(), deleted);
            EXPECT_NE(deleted, untouched);
            EXPECT_TRUE(History().IsDirty());
        }

        TEST_F(PrefabUndoLossTest, ARedoOfAnUndoneAdditionBringsNothingBackFromANodeFileThatChanged) {
            WriteNodeFile("Spare", kSoloBody);
            pugi::xml_document reference;
            pugi::xml_node element = reference.append_child("node");
            element.append_attribute("ref").set_value("nodes/Spare");
            element.append_attribute("name").set_value("Added");
            const NodeFileLoader loader = _images.MakeLoader();
            SceneNode& added = Require(_scene->InstantiateNode(element, loader, nullptr));
            added.SetGenerated(false);
            ASSERT_TRUE(History().RecordAddedNode(*_scene, added));
            ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);

            WriteNodeFile("Spare", R"(<components><component type="TransformComponent" x="50"/></components>)");
            EXPECT_EQ(_sync.Apply(), 0u);

            EXPECT_EQ(History().Redo(*_scene), EditResult::NothingToDo);
            EXPECT_FALSE(Has("Added"));
        }

        TEST_F(PrefabUndoLossTest, AChangeThatReplacesNothingDropsAStepThatHoldsARemovedComponentOfItsFile) {
            SceneNode& inner = Require(FindNodeBelow(Node("Panel"), "Inner"));
            ASSERT_TRUE(History().RemoveComponent(*_scene, inner, "QuadRendererComponent"));

            WriteNodeFile("Panel", PanelBody(0.0f, 9));
            EXPECT_EQ(_sync.Apply(), 0u);

            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        }

        TEST_F(PrefabUndoLossTest, AChangeThatReplacesNothingDropsAStepThatHoldsARemovedCanvasElementOfItsFile) {
            UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
            ASSERT_TRUE(History().RemoveListElement(*_scene, canvas, "elements", 0).has_value());

            WriteNodeFile("Screen", Format(kScreenBody, kNewPlateWidth));
            EXPECT_EQ(_sync.Apply(), 0u);

            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        }

        TEST_F(PrefabUndoLossTest, AChangeThatReplacesNothingKeepsStepsThatHoldNothingOfItsFile) {
            ASSERT_TRUE(History().RemoveNode(*_scene, Require(FindNodeBelow(Node("One"), "Dot"))));
            Move(Node("Panel"), kAppliedX);

            WriteNodeFile("Panel", PanelBody(kAppliedX, 1));
            EXPECT_EQ(_sync.Apply(), 0u);

            EXPECT_EQ(History().GetSteps().GetStepCount(), 2u);
        }

        TEST_F(PrefabUndoLossTest, ANodeFileSwapInAPlayKeepsWhatADrawWroteOutOfTheScene) {
            const String untouched = Written();
            DrawWriteLedger& drawn = CoreManager::GetDrawWriteLedger();
            drawn.BeginDraw(*_scene);
            Require(Node("One").GetComponent<TransformComponent>()).SetPosition2D({kDrawnX, 0.0f});
            drawn.EndDraw(*_scene);
            PlaySession& session = CoreManager::GetPlaySession();
            session.Play(false);
            String body(kBadgeBody);
            body.replace(body.find("<node name=\"Dot\"/>"), 0, "<node name=\"Star\"/>");
            WriteNodeFile("Badge", body);
            EXPECT_GT(_sync.Apply(), 0u);

            session.Stop();
            _sync.Update();

            EXPECT_EQ(XOf(Node("One")), kBadgeX);
            EXPECT_EQ(Written(), untouched);
        }

        TEST_F(PrefabUndoLossTest, ARevertOfOneAddedElementLeavesTheOtherApplicable) {
            AddElement("Hud", "First");
            AddElement("Hud", "Second");
            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(Node("Hud"), "UICanvasComponent First element added")));

            EXPECT_EQ(Apply(Node("Hud")).applied, 1u);

            EXPECT_TRUE(Has(Text("Screen"), "Second"));
            EXPECT_FALSE(Has(Text("Screen"), "First"));
        }

        TEST_F(PrefabUndoLossTest, AnUndoOfThatRevertLeavesBothElementsApplicable) {
            AddElement("Hud", "First");
            AddElement("Hud", "Second");
            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(Node("Hud"), "UICanvasComponent First element added")));
            ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);

            EXPECT_EQ(Apply(Node("Hud")).applied, 2u);
        }

        TEST_F(PrefabUndoLossTest, ARenamedChildIsAppliedToThePrefabAndItsOtherInstances) {
            ASSERT_TRUE(History().RenameNode(*_scene, Require(FindNodeBelow(Node("One"), "Dot")), "Spot"_intern));

            EXPECT_EQ(Apply(Node("One")).applied, 2u) << "a child added and a child removed";

            EXPECT_TRUE(Has(Text("Badge"), "Spot"));
            EXPECT_FALSE(Has(Text("Badge"), "Dot"));
            EXPECT_NE(FindNodeBelow(Node("Two"), "Spot"), nullptr);
            EXPECT_EQ(FindNodeBelow(Node("Two"), "Dot"), nullptr);
        }

        TEST_F(PrefabUndoLossTest, ARenameTypedInOneGestureRemovesOnlyTheNameOfTheFile) {
            SceneNode& dot = Require(FindNodeBelow(Node("One"), "Dot"));
            ASSERT_TRUE(History().RenameNode(*_scene, dot, "Sp"_intern, "rename"));
            ASSERT_TRUE(History().RenameNode(*_scene, dot, "Spot"_intern, "rename"));

            const uint64_t one = Node("One").GetRuntimeId();
            EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);
            EXPECT_EQ(History().GetJournal().CountRemovals(EditKey::OfChildRemoved(one, "Dot"_intern, 0)), 1u);
            EXPECT_EQ(History().GetJournal().CountRemovals(EditKey::OfChildRemoved(one, "Sp"_intern, 0)), 0u);
        }

        TEST_F(PrefabUndoLossTest, ARenamedCanvasElementIsAppliedToThePrefab) {
            UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
            SceneEditCapture capture;
            IComponent* const components[] = {&canvas};
            History().BeginEdit(*_scene, capture, components);
            At(canvas.GetRoot().children, 1)->name = "Bench"_intern;
            ASSERT_TRUE(History().CommitEdit(*_scene, capture, "Rename"));

            EXPECT_EQ(Apply(Node("Hud")).applied, 2u) << "an element added and an element removed";

            EXPECT_TRUE(Has(Text("Screen"), "Bench"));
            EXPECT_FALSE(Has(Text("Screen"), "Seat"));
        }

    }  // namespace

}  // namespace BECore::Tests
