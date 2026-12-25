// Apply to prefab: the live value of a field item goes into the node file of its instance, every instance follows with its own overrides, and what a component
// wrote in code is never taken for an edit (Edit/InstanceOverrides, "What an instance overrides").

#include <BECore/ComponentEditStateTest.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIImageComponent.h>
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

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Badge" name="One"/>
  <node ref="nodes/Badge" name="Two"/>
  <node ref="nodes/Badge" name="Mine"><components><component type="TransformComponent" x="77"/></components></node>
  <node ref="nodes/Screen" name="Hud"/>
  <node ref="nodes/Screen" name="HudTwo"/>
  <node ref="nodes/Panel" name="Panel"/>
  <node ref="nodes/Twin" name="Twin"/>
</nodes></scene></scenes></SceneManager>)";

        // By hand: comments, an attribute order of its own and an explicit default, in the form the document's writer lays a file out in
        constexpr const char* kBadge = R"(<!-- the badge -->
<node name="Badge" contentVersion="{}">
  <components>
    <!-- where it stands -->
    <component type="TransformComponent" y="0" x="10" />
    <component type="QuadRendererComponent">
      <color r="1" g="2" b="3" a="255" />
    </component>
    <component type="EditProbeComponent" number="5" title="hello" />
  </components>
  <children>
    <node name="Dot" />
  </children>
</node>
)";

        constexpr const char* kTwinBody = R"(<components><component type="ClickableComponent" actionName="a"/><component type="ClickableComponent" actionName="b"/></components>)";
        constexpr const char* kLeafBody = R"(<components><component type="TransformComponent" x="7"/></components>)";
        constexpr const char* kPanelBody = R"(<children><node ref="nodes/Leaf" name="Inner"/></children>)";
        constexpr const char* kScreenBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Plate" width="200" height="100"><children>
    <element type="UIElement" name="Seat" width="10" height="10"/>
    <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="ApplyProbe"/></components></element>
  </children></element>
</elements></component></components>)";

        constexpr float kBadgeX = 10.0f;
        constexpr float kNewX = 50.0f;
        constexpr float kMineX = 77.0f;
        constexpr float kCodeX = 90.0f;
        constexpr float kLeafX = 7.0f;
        constexpr float kInnerX = 33.0f;
        constexpr float kHalf = 0.5f;
        constexpr float kDrawnOpacity = 0.2f;
        constexpr int32_t kLayer = 3;
        constexpr Color kNewColor{9, 8, 7, 255};

        class PrefabApplyTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEnginePrefabApplyTest");
                RemoveDirectory(_folder);
                WriteBadge(Format(kBadge, kContentVersion));
                WriteNodeFile("Leaf", kLeafBody);
                WriteNodeFile("Twin", kTwinBody);
                WriteNodeFile("Panel", kPanelBody);
                WriteNodeFile("Screen", kScreenBody);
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

            void WriteBadge(StringView text) const {
                WriteFile(NodeFile("Badge"), text);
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

            static UIElement& ElementOf(const SceneNode& node, size_t child) {
                UIElement& plate = Require(At(CanvasOf(node)._elements, 0));
                return Require(At(plate.children, child));
            }

            static UIImageComponent& PictureOf(UIElement& picture) {
                return Require(static_cast<UIImageComponent*>(Require(At(picture.components, 0)).Cast<UIImageComponent>()));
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

            /// What a component's code does: a plain write, no step
            static void WriteXInCode(SceneNode& node, float x) {
                TransformOf(node).SetPosition2D({x, 0.0f});
            }

            /// The items of @p node but its name, which an instance has of its own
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
                ADD_FAILURE() << "no item " << label.data();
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
                    if (line.find(text.data()) != String::npos) {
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

        TEST_F(PrefabApplyTest, AnEditedFieldIsInTheFileEveryInstanceFollowsAndOneWithItsOwnKeepsIt) {
            EditX(Node("One"), kNewX);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x")));

            EXPECT_TRUE(result.error.empty()) << result.error.c_str();
            EXPECT_EQ(result.applied, 1u);
            EXPECT_EQ(result.files, Vector<String>{"nodes/Badge"});
            EXPECT_TRUE(result.skipped.empty()) << (result.skipped.empty() ? "" : result.skipped[0].c_str());
            EXPECT_NE(Text("Badge").find(R"(x="50")"), String::npos) << Text("Badge").c_str();
            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(XOf(Node("Two")), kNewX);
            EXPECT_TRUE(Labels(Node("One")).empty());
            EXPECT_EQ(XOf(Node("Mine")), kMineX);
            EXPECT_EQ(Labels(Node("Mine")), Vector<String>{"TransformComponent.x"});
        }

        TEST_F(PrefabApplyTest, TheFileKeepsItsLayoutAndOnlyTheValueChanges) {
            const String before = Text("Badge");
            EditX(Node("One"), kNewX);

            ASSERT_EQ(Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x"))).applied, 1u);

            EXPECT_EQ(ChangedLines(before, Text("Badge")), (Vector<String>{R"(    <component type="TransformComponent" y="0" x="50" />)"}));
        }

        TEST_F(PrefabApplyTest, WhatCodeWroteIsTakenByNoScopeAndSaidInSkipped) {
            WriteXInCode(Node("One"), kCodeX);
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, Node("One"), kLayer));

            const PrefabApplyResult node = Apply(PrefabApplyRequest::OfNode(Node("One")));
            EXPECT_EQ(node.applied, 1u) << "the layer was edited";
            ASSERT_EQ(node.skipped.size(), 1u);
            EXPECT_TRUE(Mentions(node.skipped, "written by code"));
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);

            const PrefabApplyResult component = Apply(PrefabApplyRequest::OfComponent(Node("One"), TransformOf(Node("One"))));
            EXPECT_EQ(component.applied, 0u);
            EXPECT_TRUE(component.files.empty());
            EXPECT_TRUE(Mentions(component.skipped, "written by code"));

            const String afterNode = Text("Badge");
            const PrefabApplyResult row = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x")));
            EXPECT_EQ(row.applied, 0u);
            EXPECT_TRUE(row.files.empty());
            ASSERT_EQ(row.skipped.size(), 1u);
            EXPECT_TRUE(Mentions(row.skipped, "written by code, not edited")) << row.skipped[0].c_str();
            EXPECT_EQ(Text("Badge"), afterNode);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
        }

        TEST_F(PrefabApplyTest, ARevertLeavesNoKeyInTheJournalSoItsUndoBringsBackNoEditToApply) {
            WriteXInCode(Node("One"), kCodeX);
            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(Node("One"), "TransformComponent.x")));
            ASSERT_EQ(XOf(Node("One")), kBadgeX);
            ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);
            ASSERT_EQ(XOf(Node("One")), kCodeX);
            const String before = Text("Badge");

            for (const PrefabApplyRequest& request : {PrefabApplyRequest::OfNode(Node("One")), PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x"))}) {
                const PrefabApplyResult result = Apply(request);
                EXPECT_EQ(result.applied, 0u);
                EXPECT_TRUE(result.files.empty());
                EXPECT_TRUE(Mentions(result.skipped, "written by code"));
            }
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
        }

        TEST_F(PrefabApplyTest, AnEditThatWasUndoneIsNotAnEditToApplyWhenCodeWritesTheFieldAfterwards) {
            WriteXInCode(Node("One"), kCodeX);
            EditX(Node("One"), kNewX);
            ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);
            ASSERT_EQ(XOf(Node("One")), kCodeX);
            const String before = Text("Badge");

            for (const PrefabApplyRequest& request : {PrefabApplyRequest::OfNode(Node("One")), PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x"))}) {
                const PrefabApplyResult result = Apply(request);
                EXPECT_EQ(result.applied, 0u);
                EXPECT_TRUE(Mentions(result.skipped, "written by code"));
            }
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
        }

        TEST_F(PrefabApplyTest, ARedoneEditIsAnEditToApplyAgain) {
            EditX(Node("One"), kNewX);
            ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);
            ASSERT_EQ(CoreManager::GetSceneEditHistory().Redo(*_scene), EditResult::Applied);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x")));

            EXPECT_EQ(result.applied, 1u);
            EXPECT_EQ(XOf(Node("Two")), kNewX);
        }

        TEST_F(PrefabApplyTest, ARevertThatWasUndoneAndRedoneLeavesNoEditToApplyWhateverCodeWritesNext) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            EditX(Node("One"), kNewX);
            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(Node("One"), "TransformComponent.x")));
            // Back through the edit itself and forward again: the revert comes last, and its redo forgets the key the edit's redo put back
            ASSERT_EQ(history.JumpTo(*_scene, 0), EditResult::Applied);
            ASSERT_EQ(history.JumpTo(*_scene, history.GetSteps().GetStepCount()), EditResult::Applied);
            ASSERT_EQ(XOf(Node("One")), kBadgeX);
            WriteXInCode(Node("One"), kCodeX);
            const String before = Text("Badge");

            for (const PrefabApplyRequest& request : {PrefabApplyRequest::OfNode(Node("One")), PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x"))}) {
                const PrefabApplyResult result = Apply(request);
                EXPECT_EQ(result.applied, 0u);
                EXPECT_TRUE(result.files.empty());
            }
            EXPECT_EQ(Text("Badge"), before);
        }

        TEST_F(PrefabApplyTest, ARevertAllLeavesNoKeyInTheJournalEither) {
            EditX(Node("One"), kNewX);
            ASSERT_TRUE(_overrides.RevertAll(*_scene, Node("One")));
            ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);
            ASSERT_EQ(XOf(Node("One")), kNewX);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

            EXPECT_EQ(result.applied, 0u);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
        }

        TEST_F(PrefabApplyTest, TwoComponentsAndTheLayerAreOneWritePerComponentAndOneSave) {
            SceneNode& one = Node("One");
            QuadRendererComponent& quad = Require(one.GetComponent<QuadRendererComponent>());
            Edit({&TransformOf(one), &quad}, [&] {
                TransformOf(one).SetPosition2D({kNewX, 0.0f});
                quad._color = kNewColor;
            });
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, one, kLayer));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

            EXPECT_TRUE(result.error.empty()) << result.error.c_str();
            EXPECT_EQ(result.applied, 3u);
            EXPECT_TRUE(result.skipped.empty());
            EXPECT_EQ(result.files, Vector<String>{"nodes/Badge"});
            const NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            EXPECT_EQ(document->PeekHistory().GetStepCount(), 3u) << "the node and two components";
            EXPECT_FALSE(document->HasUnsavedEdits());
            EXPECT_EQ(Node("Two").GetLayer(), kLayer);
            EXPECT_EQ(Require(Node("Two").GetComponent<QuadRendererComponent>())._color.r, kNewColor.r);
            EXPECT_TRUE(Labels(Node("One")).empty());
        }

        TEST_F(PrefabApplyTest, AFieldOfAnElementIsFoundByNameWhereTheCanvasHoldsItAtAnotherPlace) {
            // An element ahead of the kept ones: Seat and Picture stand one place further than in the file
            XmlDocument data;
            ASSERT_TRUE(data.LoadFromString(R"(<element type="UIElement" name="New" width="5" height="5"/>)"));
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromXmlNode(data.GetRoot()));
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertLoadedListElement(*_scene, CanvasOf(Node("Hud")), "elements[0].children", 0, reader).has_value());
            UIElement& seat = ElementOf(Node("Hud"), 1);
            UIElement& picture = ElementOf(Node("Hud"), 2);
            Edit({&CanvasOf(Node("Hud"))}, [&] {
                seat.opacity = kHalf;
                PictureOf(picture).stretch = true;
            });

            // The added element is another item: only the two fields are asked for, so the file keeps its own order
            const PrefabApplyResult first = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("Hud"), "UICanvasComponent Plate/Seat.opacity")));
            const PrefabApplyResult second = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("Hud"), "UICanvasComponent Plate/Picture UIImageComponent.stretch")));

            EXPECT_TRUE(first.error.empty() && second.error.empty()) << first.error.c_str() << second.error.c_str();
            EXPECT_EQ(first.applied + second.applied, 2u);
            EXPECT_NE(Text("Screen").find(R"(opacity="0.5")"), String::npos) << Text("Screen").c_str();
            EXPECT_NE(Text("Screen").find(R"(stretch="true")"), String::npos);
            EXPECT_EQ(Text("Screen").find("New"), String::npos);
            EXPECT_EQ(ElementOf(Node("HudTwo"), 0).opacity, kHalf);
            EXPECT_TRUE(PictureOf(ElementOf(Node("HudTwo"), 1)).stretch);
        }

        TEST_F(PrefabApplyTest, WhatADrawWroteOverTheEditedValueIsNotWrittenIntoTheFile) {
            UIElement& seat = ElementOf(Node("Hud"), 0);
            Edit({&CanvasOf(Node("Hud"))}, [&] { seat.opacity = kHalf; });
            DrawWriteLedger& ledger = CoreManager::GetDrawWriteLedger();
            ledger.BeginDraw(*_scene);
            seat.opacity = kDrawnOpacity;
            ledger.EndDraw(*_scene);
            ASSERT_EQ(seat.opacity, kDrawnOpacity);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("Hud"), "UICanvasComponent Plate/Seat.opacity")));

            EXPECT_EQ(result.applied, 1u) << result.error.c_str();
            EXPECT_NE(Text("Screen").find(R"(opacity="0.5")"), String::npos) << Text("Screen").c_str();
            EXPECT_EQ(ElementOf(Node("HudTwo"), 0).opacity, kHalf);
        }

        TEST_F(PrefabApplyTest, AnItemBelowANestedInstanceIsAnOverrideOfItInTheOuterFile) {
            EditX(Below(Node("Panel"), "Inner"), kInnerX);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Below(Node("Panel"), "Inner"), "TransformComponent.x")));

            EXPECT_TRUE(result.error.empty()) << result.error.c_str();
            EXPECT_TRUE(result.skipped.empty()) << (result.skipped.empty() ? "" : result.skipped[0].c_str());
            EXPECT_EQ(result.files, Vector<String>{"nodes/Panel"});
            EXPECT_NE(Text("Panel").find(R"(x="33")"), String::npos) << Text("Panel").c_str();
            EXPECT_NE(Text("Leaf").find(R"(x="7")"), String::npos);
            EXPECT_EQ(XOf(Below(Node("Panel"), "Inner")), kInnerX);
            EXPECT_TRUE(Labels(Below(Node("Panel"), "Inner")).empty());
        }

        TEST_F(PrefabApplyTest, AGroupTheDocumentRefusesIsSkippedWithItsTextAndTheOthersAreWritten) {
            SceneNode& one = Node("One");
            EditProbeComponent& probe = Require(one.GetComponent<EditProbeComponent>());
            Edit({&TransformOf(one), &probe}, [&] {
                TransformOf(one).SetPosition2D({kNewX, 0.0f});
                probe.serial = 5;  // read only: the document does not write it
            });

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

            EXPECT_EQ(result.applied, 1u);
            ASSERT_EQ(result.skipped.size(), 1u);
            EXPECT_TRUE(Mentions(result.skipped, "serial"));
            EXPECT_NE(Text("Badge").find(R"(x="50")"), String::npos);
            EXPECT_EQ(XOf(Node("Two")), kNewX);
            EXPECT_EQ(Require(Node("Two").GetComponent<EditProbeComponent>()).serial, 1);
        }

        TEST_F(PrefabApplyTest, AValueNoLeafCanSayIsRefusedByItsFieldAndNothingOfTheComponentIsWritten) {
            SceneNode& one = Node("One");
            EditProbeComponent& probe = Require(one.GetComponent<EditProbeComponent>());
            Edit({&probe}, [&] {
                probe.title = "changed";
                probe.values.push_back(9);
            });
            const String before = Text("Badge");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfComponent(Node("One"), probe));

            EXPECT_EQ(result.applied, 0u);
            EXPECT_TRUE(result.files.empty());
            EXPECT_EQ(result.skipped.size(), 2u);
            EXPECT_TRUE(Mentions(result.skipped, "values"));
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(Require(Node("Two").GetComponent<EditProbeComponent>()).title, "hello");
        }

        TEST_F(PrefabApplyTest, AnItemTheHistoryCannotAddressIsSkippedWithItsRefusalAtEveryScope) {
            SceneNode& twin = Node("Twin");
            ASSERT_EQ(twin.GetComponents().size(), 2u) << "the file holds two components of one class";
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveComponent(*_scene, twin, "ClickableComponent"));
            const String before = Text("Twin");

            const PrefabApplyResult all = Apply(PrefabApplyRequest::OfNode(twin));
            const PrefabApplyResult row = Apply(PrefabApplyRequest::OfItem(ItemOf(twin, "ClickableComponent removed")));

            EXPECT_EQ(all.applied, 0u);
            EXPECT_TRUE(Mentions(all.skipped, "a second one that the node file holds"));
            EXPECT_EQ(row.applied, 0u);
            EXPECT_TRUE(Mentions(row.skipped, "a second one that the node file holds"));
            EXPECT_EQ(Text("Twin"), before);
        }

        TEST_F(PrefabApplyTest, AFailedSaveTakesWhatTheApplyWroteOutOfTheSharedDocument) {
            EditX(Node("One"), kNewX);
            const String before = Text("Badge");
            ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay").has_value());
            MakeDirectory(_folder / "overlay" / "config" / "nodes" / "Badge.xml");  // where the save would write
            NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            const size_t position = document->PeekHistory().GetPosition();

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x")));

            EXPECT_EQ(result.applied, 0u);
            EXPECT_TRUE(result.files.empty());
            EXPECT_TRUE(Mentions({result.error}, "could not be saved")) << result.error.c_str();
            EXPECT_FALSE(document->HasUnsavedEdits());
            EXPECT_EQ(document->PeekHistory().GetPosition(), position);
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(XOf(Node("Two")), kBadgeX);
            EXPECT_EQ(XOf(Node("One")), kNewX);
        }

        TEST_F(PrefabApplyTest, AFailedSaveLeavesADocumentWithAFullHistoryAsItWas) {
            NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            ASSERT_NO_FATAL_FAILURE(FillHistory(*document));
            EditX(Node("One"), kNewX);
            const String before = Text("Badge");
            ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay").has_value());
            MakeDirectory(_folder / "overlay" / "config" / "nodes" / "Badge.xml");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x")));

            EXPECT_TRUE(Mentions({result.error}, "what was written is taken back")) << result.error.c_str();
            EXPECT_FALSE(document->HasUnsavedEdits());
            EXPECT_EQ(Text("Badge"), before);
        }

        TEST_F(PrefabApplyTest, UnsavedEditsOfTheNodeFileWindowAreSavedWithTheApplyAndTheResultSaysSo) {
            NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            ASSERT_TRUE(document->Set({"number", {}, String("EditProbeComponent"), 0}, PropertyValue(std::in_place_type<int64_t>, 77)).has_value());
            ASSERT_TRUE(document->HasUnsavedEdits());
            EditX(Node("One"), kNewX);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(ItemOf(Node("One"), "TransformComponent.x")));

            EXPECT_EQ(result.applied, 1u);
            EXPECT_TRUE(Mentions(result.notes, "node file window"));
            EXPECT_FALSE(document->HasUnsavedEdits());
            EXPECT_NE(Text("Badge").find(R"(number="77")"), String::npos) << Text("Badge").c_str();
            EXPECT_NE(Text("Badge").find(R"(x="50")"), String::npos);
        }

        TEST_F(PrefabApplyTest, DuringAPlayNothingIsWritten) {
            EditX(Node("One"), kNewX);
            const InstanceOverride item = ItemOf(Node("One"), "TransformComponent.x");
            const String before = Text("Badge");
            CoreManager::GetPlaySession().Reset();

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(item));

            EXPECT_FALSE(result.error.empty());
            EXPECT_EQ(result.applied, 0u);
            EXPECT_EQ(Text("Badge"), before);
        }

        TEST_F(PrefabApplyTest, AFileThatDoesNotLoadIsTheErrorAndNothingIsWritten) {
            EditX(Node("One"), kNewX);
            const InstanceOverride item = ItemOf(Node("One"), "TransformComponent.x");
            WriteBadge("<node name=\"Badge\"");
            const String before = Text("Badge");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(item));

            EXPECT_TRUE(Mentions({result.error}, "nodes/Badge")) << result.error.c_str();
            EXPECT_EQ(result.applied, 0u);
            EXPECT_TRUE(result.files.empty());
            EXPECT_EQ(Text("Badge"), before);
        }

    }  // namespace

}  // namespace BECore::Tests
