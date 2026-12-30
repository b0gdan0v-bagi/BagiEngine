// What an instance of a node file overrides of it, item by item, as a save of the edited scene would write it.

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/ClipRectComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIImageComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // The scene writes overrides into Changed, into the instance its file nests too
        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Badge"/>
  <node ref="nodes/Badge" name="Changed">
    <components><component type="QuadRendererComponent"><color r="200" g="2" b="3" a="255"/></component></components>
    <patch-set at-path="children[Pin].components[type=TransformComponent]" x="30"/>
  </node>
  <node ref="nodes/Screen"/>
  <node ref="nodes/Twins"/>
  <node name="Holder"><components><component type="TransformComponent"/></components><children><node ref="nodes/Leaf"/></children></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr const char* kBadgeBody = R"(<components>
  <component type="TransformComponent" x="{}"/>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>
  <component type="ClipRectComponent"/>
</components><children>
  <node name="Dot"><components><component type="TransformComponent" x="1"/></components></node>
  <node ref="nodes/Leaf" name="Pin"><components><component type="TransformComponent" y="2"/></components></node>
</children>)";

        constexpr const char* kLeafBody = R"(<components><component type="TransformComponent" x="7"/></components>)";

        constexpr const char* kScreenBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Plate" width="200" height="100"><children>
    <element type="UIElement" name="Seat" width="10" height="10"/>
    <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="OverrideProbeAuthored"/></components></element>
  </children></element>
</elements></component></components>)";

        constexpr const char* kTwinsBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Same" width="10" height="10"/>
  <element type="UIElement" name="Same" width="20" height="20"/>
</elements></component></components>)";

        constexpr float kBadgeX = 10.0f;
        constexpr float kNewX = 50.0f;
        constexpr float kPersonX = 33.0f;
        constexpr int32_t kPersonLayer = 3;
        constexpr Color kPrefabColor{1, 2, 3, 255};
        constexpr Color kPersonColor{90, 2, 3, 255};

        using Labels = Vector<String>;

        class InstanceOverridesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineInstanceOverridesTest");
                RemoveDirectory(_folder);
                WriteBadge(kBadgeX);
                WriteNodeFile("Leaf", kLeafBody);
                WriteNodeFile("Screen", kScreenBody);
                WriteNodeFile("Twins", kTwinsBody);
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
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            void WriteNodeFile(StringView name, StringView body) const {
                WriteFile(_folder / "root" / "config" / "nodes" / Format("{}.xml", name), Format(R"(<node name="{}" contentVersion="{}">{}</node>)", name, kContentVersion, body));
            }

            void WriteBadge(float x) const {
                WriteNodeFile("Badge", Format(kBadgeBody, x));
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

            /// Writes the x of the transform and leaves the rest as it is
            static void MoveToX(const SceneNode& node, float x) {
                TransformComponent& transform = TransformOf(node);
                transform.SetPosition2D({x, transform.GetPosition2D().y});
            }

            static QuadRendererComponent& QuadOf(const SceneNode& node) {
                return Require(node.GetComponent<QuadRendererComponent>());
            }

            static UICanvasComponent& CanvasOf(const SceneNode& node) {
                return Require(node.GetComponent<UICanvasComponent>());
            }

            /// The authored element of the canvas of @p node at @p path of child places from `elements`
            static UIElement& ElementOf(const SceneNode& node, size_t top, Optional<size_t> child = {}) {
                UIElement& element = Require(At(CanvasOf(node)._elements, top));
                return child ? Require(At(element.children, *child)) : element;
            }

            static UIImageComponent& PictureOf(const SceneNode& screen) {
                UIElement& picture = ElementOf(screen, 0, 1);
                return Require(static_cast<UIImageComponent*>(Require(At(picture.components, 0)).Cast<UIImageComponent>()));
            }

            void AddElement(const SceneNode& node, StringView path, Optional<size_t> at, StringView name) const {
                XmlDocument data;
                ASSERT_TRUE(data.LoadFromString(Format(R"(<element type="UIElement" name="{}" width="5" height="5"/>)", name)));
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromXmlNode(data.GetRoot()));
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertLoadedListElement(*_scene, CanvasOf(node), path, at, reader).has_value());
            }

            void RemoveElement(const SceneNode& node, StringView path, size_t at) const {
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveListElement(*_scene, CanvasOf(node), path, at).has_value());
            }

            /// An authored child of @p parent made of the reference @p text
            SceneNode& AddInstance(SceneNode& parent, StringView text) {
                pugi::xml_document reference;
                EXPECT_TRUE(reference.load_buffer(text.data(), text.size()));
                const NodeFileLoader loader = _images.MakeLoader();
                const IntrusivePtr<SceneNode> node = _scene->InstantiateNode(reference.document_element(), loader, &parent);
                SceneNode& made = Require(node);
                made.SetGenerated(false);
                return made;
            }

            static SceneNode& AddPlain(SceneNode& parent, StringView name) {
                SceneNode& child = Require(parent.AddChild(PoolString::Intern(name)));
                child.SetGenerated(false);
                return child;
            }

            /// What @p write does, as a draw of the edited scene
            template <typename TWrite>
            void Drawn(const TWrite& write) {
                DrawWriteLedger& ledger = CoreManager::GetDrawWriteLedger();
                ledger.BeginDraw(*_scene);
                write();
                ledger.EndDraw(*_scene);
            }

            Labels LabelsOf(SceneNode& node) {
                Labels labels;
                for (const InstanceOverride& item : _overrides.Of(node)) {
                    labels.push_back(item.label);
                }
                eastl::sort(labels.begin(), labels.end());
                return labels;
            }

            static Labels Sorted(Labels labels) {
                eastl::sort(labels.begin(), labels.end());
                return labels;
            }

            /// The item of @p node with the label @p label; a test that fails without it gets an empty one, which nothing reverts
            InstanceOverride ItemOf(SceneNode& node, StringView label) {
                for (const InstanceOverride& item : _overrides.Of(node)) {
                    if (StringView(item.label.data(), item.label.size()) == label) {
                        return item;
                    }
                }
                ADD_FAILURE() << "no item " << label.data();
                return {};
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

            void Step(bool undo) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                ASSERT_EQ(undo ? history.Undo(*_scene) : history.Redo(*_scene), EditResult::Applied);
            }

            static size_t StepCount() {
                return CoreManager::GetSceneEditHistory().GetSteps().GetStepCount();
            }

            /// Reverts the item @p label that @p change gives the instance @p name, and expects the scene back as it saved before, undone and redone too
            template <typename TChange>
            void ExpectReverted(StringView name, StringView label, const TChange& change) {
                SCOPED_TRACE(label.data());
                const String pristine = Written();
                change(Node(name));
                const String overridden = Written();
                ASSERT_NE(overridden, pristine);
                CoreManager::GetSceneEditHistory().Clear();

                ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(Node(name), label)));
                EXPECT_EQ(Written(), pristine);
                EXPECT_EQ(StepCount(), 1u);
                Step(true);
                EXPECT_EQ(Written(), overridden);
                Step(false);
                EXPECT_EQ(Written(), pristine);
            }

            /// Whether a save writes the node at @p place of the scene as a reference with nothing but its node file
            bool IsSavedBare(size_t place) {
                XmlDocument document;
                EXPECT_TRUE(document.LoadFromString(kSceneConfig));
                const NodeFileLoader loader = _images.MakeLoader();
                const AuthoredView authored(*_scene);
                EXPECT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), *_scene, &loader));
                pugi::xml_node node = document.GetRoot().GetPugiNode().child("scenes").child("scene").child("nodes").child("node");
                while (place-- > 0) {
                    node = node.next_sibling();
                }
                const pugi::xml_attribute first = node.first_attribute();
                return StringView(first.name()) == "ref" && !first.next_attribute() && !node.first_child();
            }

            /// For each instance at the top of the scene: no item exactly when its saved reference is bare
            void ExpectAgreementWithTheSave() {
                const auto& nodes = _scene->GetRootNode().GetChildren();
                for (size_t i = 0; i < nodes.size(); ++i) {
                    if (!nodes[i]->GetSourceRef().Empty()) {
                        EXPECT_EQ(_overrides.Of(*nodes[i]).empty(), IsSavedBare(i)) << "instance " << nodes[i]->GetName().CStr();
                    }
                }
            }

            Path _folder;
            FileSystem _fileSystem;
            NodeFileImages _images{_fileSystem};
            XmlDocument _config;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            InstanceOverrides _overrides{_images};
        };

        TEST_F(InstanceOverridesTest, AnUntouchedInstanceHasNoneWhateverItsFileDeclaresForWhatItNests) {
            EXPECT_TRUE(LabelsOf(Node("Badge")).empty());
            EXPECT_TRUE(LabelsOf(Node("Screen")).empty());
            // Two elements of one name, which differ from nothing
            EXPECT_TRUE(LabelsOf(Node("Twins")).empty());
            EXPECT_TRUE(LabelsOf(Below(Node("Badge"), "Pin")).empty());
        }

        TEST_F(InstanceOverridesTest, WhatTheSceneWritesIsListedBelowTheAskedNode) {
            EXPECT_EQ(LabelsOf(Node("Changed")), Sorted({"name", "QuadRendererComponent.color", "Pin: TransformComponent.x"}));
            // The nested instance is read against what the outer file makes of it
            SceneNode& pin = Below(Node("Changed"), "Pin");
            EXPECT_EQ(LabelsOf(pin), Labels{"TransformComponent.x"});
            EXPECT_EQ(_overrides.FindBase(pin), &Node("Changed"));
        }

        TEST_F(InstanceOverridesTest, ComponentsAndChildrenThatComeAndGoAreOneItemEach) {
            SceneNode& badge = Node("Badge");
            badge.SetLayer(kPersonLayer);
            QuadOf(badge).SetEnabled(false);
            badge.AddComponent(New<ClickableComponent>());
            badge.RemoveComponent("ClipRectComponent"_intern);
            badge.RemoveChild(&Below(badge, "Dot"));
            SceneNode& star = AddPlain(badge, "Star");
            star.AddComponent(New<TransformComponent>());
            SceneNode& tip = AddPlain(star, "Tip");
            // A generated node is on neither side
            badge.AddChild("Made"_intern);

            EXPECT_EQ(LabelsOf(badge), Sorted({"layer", "QuadRendererComponent.enabled", "ClickableComponent added", "ClipRectComponent removed", "child Dot removed", "child Star added"}));
            EXPECT_EQ(LabelsOf(star), Labels{"child Star added"});
            EXPECT_TRUE(LabelsOf(tip).empty());
            EXPECT_EQ(_overrides.FindBase(tip), &badge);
        }

        TEST_F(InstanceOverridesTest, AnAddedInstanceIsReadAgainstItsOwnNodeFile) {
            SceneNode& added = AddInstance(Node("Badge"), R"(<node ref="nodes/Leaf" name="Extra"/>)");
            TransformOf(added).SetPosition2D({kPersonX, 0.0f});

            EXPECT_EQ(LabelsOf(Node("Badge")), Sorted({"child Extra added", "Extra: name", "Extra: TransformComponent.x"}));
            EXPECT_EQ(LabelsOf(added), Sorted({"name", "TransformComponent.x"}));
            EXPECT_EQ(_overrides.FindBase(added), &added);
        }

        TEST_F(InstanceOverridesTest, ACanvasIsListedElementByElement) {
            SceneNode& screen = Node("Screen");
            ElementOf(screen, 0).blocksInput = true;
            PictureOf(screen).sprite = "OverrideProbeOther"_intern;
            RemoveElement(screen, "elements[0].children", 0);
            AddElement(screen, "elements[0].children", {}, "Extra");

            EXPECT_EQ(LabelsOf(screen), Sorted({"UICanvasComponent Plate.blocksInput", "UICanvasComponent Plate/Picture UIImageComponent.sprite", "UICanvasComponent Plate/Seat element removed",
                                                "UICanvasComponent Plate/Extra element added"}));
        }

        TEST_F(InstanceOverridesTest, ACanvasWhoseElementsNamesCannotTellApartIsOneItem) {
            SceneNode& twins = Node("Twins");
            ElementOf(twins, 1).blocksInput = true;

            EXPECT_EQ(LabelsOf(twins), Labels{"UICanvasComponent as a whole"});

            // Kept elements in another order are no item by item change either
            SceneNode& screen = Node("Screen");
            auto& children = ElementOf(screen, 0).children;
            eastl::swap(children[0], children[1]);
            EXPECT_EQ(LabelsOf(screen), Labels{"UICanvasComponent as a whole"});
        }

        TEST_F(InstanceOverridesTest, AValueOnlyADrawWroteIsNoOverrideAndAnOverrideADrawCoversStaysOne) {
            SceneNode& badge = Node("Badge");
            SceneNode& changed = Node("Changed");
            SceneNode& screen = Node("Screen");
            EXPECT_TRUE(LabelsOf(badge).empty());

            Drawn([&] {
                QuadOf(badge)._color = kPersonColor;
                QuadOf(changed)._color = kPrefabColor;
                ElementOf(screen, 0, 0).name = "Shown"_intern;
                PictureOf(screen).sprite = "OverrideProbeDrawn"_intern;
            });

            EXPECT_TRUE(LabelsOf(badge).empty());
            EXPECT_TRUE(LabelsOf(screen).empty());
            EXPECT_EQ(LabelsOf(changed), Sorted({"name", "QuadRendererComponent.color", "Pin: TransformComponent.x"}));
        }

        TEST_F(InstanceOverridesTest, AnInstanceHasNoItemExactlyWhenItsSavedReferenceIsBare) {
            ExpectAgreementWithTheSave();

            Node("Badge").SetLayer(kPersonLayer);
            ElementOf(Node("Screen"), 0, 0).blocksInput = true;
            ElementOf(Node("Twins"), 0).blocksInput = true;
            ExpectAgreementWithTheSave();

            Node("Badge").SetLayer(0);
            ElementOf(Node("Screen"), 0, 0).blocksInput = false;
            ElementOf(Node("Twins"), 0).blocksInput = false;
            Drawn([this] { PictureOf(Node("Screen")).sprite = "OverrideProbeDrawn"_intern; });
            ExpectAgreementWithTheSave();
        }

        TEST_F(InstanceOverridesTest, ANodeUnderNoInstanceHasNone) {
            SceneNode& holder = Node("Holder");
            TransformOf(holder).SetPosition2D({kPersonX, 0.0f});

            EXPECT_TRUE(LabelsOf(holder).empty());
            EXPECT_TRUE(LabelsOf(_scene->GetRootNode()).empty());
            EXPECT_EQ(_overrides.FindBase(holder), nullptr);
        }

        TEST_F(InstanceOverridesTest, TheListFollowsTheNodeAndTheImages) {
            SceneNode& badge = Node("Badge");
            EXPECT_TRUE(LabelsOf(badge).empty());

            TransformOf(Below(badge, "Dot")).SetPosition2D({kPersonX, 0.0f});
            EXPECT_EQ(LabelsOf(badge), Labels{"Dot: TransformComponent.x"});

            WriteBadge(kNewX);
            Vector<NodeFileImages::Change> changes;
            _images.CollectChanges(changes);
            _images.Take(eastl::move(changes));
            EXPECT_EQ(LabelsOf(badge), Sorted({"Dot: TransformComponent.x", "TransformComponent.x"}));
        }

        // The live instance keeps its whole content; against a prefab cut by the limit, what stands below the cut would read as added
        TEST_F(InstanceOverridesTest, AnInstanceWhoseFilesNowComposePastALimitHasNothingToRevert) {
            SceneNode& badge = Node("Badge");
            for (size_t i = 0; i < kMaxNodeNestingDepth; ++i) {
                WriteNodeFile(Format("Chain{}", i), Format(R"(<children><node ref="nodes/Chain{}"/></children>)", i + 1));
            }
            WriteNodeFile(Format("Chain{}", kMaxNodeNestingDepth), kLeafBody);
            WriteNodeFile("Badge", R"(<children><node ref="nodes/Chain0"/></children>)");
            Vector<NodeFileImages::Change> changes;
            _images.CollectChanges(changes);
            _images.Take(eastl::move(changes));

            EXPECT_TRUE(LabelsOf(badge).empty());
            EXPECT_FALSE(_overrides.RevertAll(*_scene, badge));
            EXPECT_NE(FindNodeBelow(badge, "Dot"), nullptr);
            EXPECT_NE(FindNodeBelow(badge, "Pin"), nullptr);
        }

        TEST_F(InstanceOverridesTest, ASettledQuestionAllocatesNothing) {
            SceneNode& screen = Node("Screen");
            ElementOf(screen, 0).blocksInput = true;
            Drawn([&] { PictureOf(screen).sprite = "OverrideProbeDrawn"_intern; });
            ASSERT_EQ(_overrides.Of(screen).size(), 1u);
            ASSERT_EQ(_overrides.Of(screen).size(), 1u);

            ExpectNoAllocations([&] { EXPECT_EQ(_overrides.Of(screen).size(), 1u); });
        }

        TEST_F(InstanceOverridesTest, ARevertOfTheNameGivesThatOfTheNodeFile) {
            SceneNode& badge = Node("Badge");
            const String pristine = Written();
            badge.SetName("Renamed"_intern);
            const String renamed = Written();

            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(badge, "name")));

            EXPECT_EQ(Written(), pristine);
            Step(true);
            EXPECT_EQ(Written(), renamed);
        }

        TEST_F(InstanceOverridesTest, ARevertOfAValueGivesThePrefabsValue) {
            ExpectReverted("Badge", "layer", [](SceneNode& badge) { badge.SetLayer(kPersonLayer); });
            ExpectReverted("Badge", "QuadRendererComponent.color", [](SceneNode& badge) { QuadOf(badge)._color = kPersonColor; });
            ExpectReverted("Badge", "QuadRendererComponent.enabled", [](SceneNode& badge) { QuadOf(badge).SetEnabled(false); });
            ExpectReverted("Badge", "Pin: TransformComponent.x", [](SceneNode& badge) { MoveToX(Below(badge, "Pin"), kPersonX); });
            ExpectReverted("Screen", "UICanvasComponent Plate/Seat.blocksInput", [](SceneNode& screen) { ElementOf(screen, 0, 0).blocksInput = true; });
            ExpectReverted("Screen", "UICanvasComponent Plate/Picture UIImageComponent.sprite", [](SceneNode& screen) { PictureOf(screen).sprite = "OverrideProbeOther"_intern; });
        }

        TEST_F(InstanceOverridesTest, ARevertOfWhatCameOrWentTakesItAwayOrBringsItBack) {
            ExpectReverted("Badge", "ClickableComponent added", [](SceneNode& badge) { badge.AddComponent(New<ClickableComponent>()); });
            ExpectReverted("Badge", "ClipRectComponent removed", [](SceneNode& badge) { badge.RemoveComponent("ClipRectComponent"_intern); });
            ExpectReverted("Badge", "QuadRendererComponent removed", [](SceneNode& badge) { badge.RemoveComponent("QuadRendererComponent"_intern); });
            ExpectReverted("Badge", "child Star added", [](SceneNode& badge) { AddPlain(badge, "Star"); });
            ExpectReverted("Badge", "child Dot removed", [](SceneNode& badge) { badge.RemoveChild(&Below(badge, "Dot")); });
            ExpectReverted("Badge", "child Pin removed", [](SceneNode& badge) { badge.RemoveChild(&Below(badge, "Pin")); });
            // The child that came back is the instance the file nests
            EXPECT_EQ(Below(Node("Badge"), "Pin").GetSourceRef(), "nodes/Leaf"_intern);
        }

        TEST_F(InstanceOverridesTest, ARevertOfAListOfACanvasTakesItsItemAwayOrBringsItBack) {
            ExpectReverted("Screen", "UICanvasComponent Plate/Extra element added", [this](SceneNode& screen) { AddElement(screen, "elements[0].children", {}, "Extra"); });
            ExpectReverted("Screen", "UICanvasComponent Plate/Seat element removed", [this](SceneNode& screen) { RemoveElement(screen, "elements[0].children", 0); });
            ExpectReverted("Screen", "UICanvasComponent Plate element removed", [this](SceneNode& screen) { RemoveElement(screen, "elements", 0); });
            ExpectReverted("Screen", "UICanvasComponent Plate/Picture UIImageComponent removed", [this](SceneNode& screen) { RemoveElement(screen, "elements[0].children[1].components", 0); });
            ExpectReverted("Screen", "UICanvasComponent Plate/Seat UIImageComponent added", [this](SceneNode& screen) {
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertListElement(*_scene, CanvasOf(screen), "elements[0].children[0].components", {}, "UIImageComponent").has_value());
            });
            ExpectReverted("Twins", "UICanvasComponent as a whole", [](SceneNode& twins) { ElementOf(twins, 1).blocksInput = true; });
        }

        TEST_F(InstanceOverridesTest, ARevertOfAFieldADrawCoversKeepsTheDrawOutOfTheSaveAndItsUndoBringsTheOverrideBack) {
            SceneNode& changed = Node("Changed");
            const String overridden = Written();
            // Another value than the prefab's, and the prefab's own: then the revert writes what the object holds already
            for (const Color drawn : {kPersonColor, kPrefabColor}) {
                const auto draw = [&] { Drawn([&] { QuadOf(changed)._color = drawn; }); };
                draw();
                CoreManager::GetSceneEditHistory().Clear();

                ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(changed, "QuadRendererComponent.color")));
                draw();
                EXPECT_EQ(LabelsOf(changed), Sorted({"name", "Pin: TransformComponent.x"}));
                EXPECT_EQ(Written().find("QuadRendererComponent"), Written().rfind("QuadRendererComponent"));
                EXPECT_EQ(StepCount(), 1u);
                Step(true);
                EXPECT_EQ(Written(), overridden);
                draw();
                EXPECT_EQ(Written(), overridden);
            }
        }

        TEST_F(InstanceOverridesTest, RevertAllLeavesABareReferenceButForTheNameInOneStep) {
            SceneNode& badge = Node("Badge");
            badge.SetName("Renamed"_intern);
            const String renamed = Written();
            badge.SetLayer(kPersonLayer);
            QuadOf(badge)._color = kPersonColor;
            QuadOf(badge).SetEnabled(false);
            badge.AddComponent(New<ClickableComponent>());
            badge.RemoveComponent("ClipRectComponent"_intern);
            // The nested instance moved ahead of its sibling: removed and added until both are reverted
            ASSERT_TRUE(_scene->MoveNode(Below(badge, "Pin"), &badge, 0));
            TransformOf(Below(badge, "Dot")).SetPosition2D({kPersonX, 0.0f});
            AddPlain(badge, "Star");
            TransformOf(AddInstance(badge, R"(<node ref="nodes/Leaf" name="Extra"/>)")).SetPosition2D({kPersonX, 0.0f});
            const String overridden = Written();
            CoreManager::GetSceneEditHistory().Clear();

            ASSERT_TRUE(_overrides.RevertAll(*_scene, badge));

            EXPECT_EQ(LabelsOf(badge), Labels{"name"});
            EXPECT_EQ(Written(), renamed);
            EXPECT_EQ(StepCount(), 1u);
            Step(true);
            EXPECT_EQ(Written(), overridden);
            Step(false);
            EXPECT_EQ(Written(), renamed);
            EXPECT_FALSE(_overrides.RevertAll(*_scene, Node("Renamed")));
            EXPECT_EQ(StepCount(), 1u);
        }

        TEST_F(InstanceOverridesTest, RevertAllOfACanvasPutsSeveralRemovedElementsBackInTheirOrder) {
            SceneNode& screen = Node("Screen");
            const String pristine = Written();
            AddElement(screen, "elements[0].children", 0, "Extra");
            RemoveElement(screen, "elements[0].children", 2);
            RemoveElement(screen, "elements[0].children", 1);
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertListElement(*_scene, CanvasOf(screen), "elements[0].components", {}, "UIImageComponent").has_value());
            ElementOf(screen, 0).blocksInput = true;
            const String overridden = Written();
            CoreManager::GetSceneEditHistory().Clear();

            ASSERT_TRUE(_overrides.RevertAll(*_scene, screen));

            EXPECT_EQ(Written(), pristine);
            Step(true);
            EXPECT_EQ(Written(), overridden);
            Step(false);
            EXPECT_EQ(Written(), pristine);
        }

        TEST_F(InstanceOverridesTest, WhatWasReplacedComesBackOnlyOnceTheReplacementIsReverted) {
            SceneNode& badge = Node("Badge");
            const String pristine = Written();
            badge.RemoveChild(&Below(badge, "Dot"));
            AddInstance(badge, R"(<node ref="nodes/Leaf" name="Dot"/>)");
            CoreManager::GetSceneEditHistory().Clear();

            const InstanceOverride removed = ItemOf(badge, "child Dot removed");
            EXPECT_FALSE(removed.IsRevertible());
            EXPECT_FALSE(_overrides.Revert(*_scene, removed));
            EXPECT_EQ(StepCount(), 0u);

            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(badge, "child Dot added")));
            ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(badge, "child Dot removed")));
            EXPECT_EQ(Written(), pristine);
        }

        TEST_F(InstanceOverridesTest, AnItemThatIsNoLongerThereRecordsNothing) {
            SceneNode& changed = Node("Changed");
            const InstanceOverride color = ItemOf(changed, "QuadRendererComponent.color");
            ASSERT_TRUE(_overrides.Revert(*_scene, color));
            CoreManager::GetSceneEditHistory().Clear();

            EXPECT_FALSE(_overrides.Revert(*_scene, color));

            const InstanceOverride pin = ItemOf(Below(changed, "Pin"), "TransformComponent.x");
            changed.RemoveChild(&Below(changed, "Pin"));
            EXPECT_FALSE(_overrides.Revert(*_scene, pin));
            EXPECT_EQ(StepCount(), 0u);
        }

        // What the journal says about the items: a thing a person did through the history is edited, the same done in code is not

        TEST_F(InstanceOverridesTest, AComponentAndAChildDoneThroughTheHistoryAreEditedAndTheSameInCodeAreNot) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& badge = Node("Badge");
            SceneNode& changed = Node("Changed");
            ASSERT_TRUE(history.AddComponent(*_scene, badge, New<ClickableComponent>()));
            ASSERT_TRUE(history.RemoveComponent(*_scene, badge, "ClipRectComponent"));
            ASSERT_NE(history.AddNode(*_scene, "Star"_intern, &badge), nullptr);
            ASSERT_TRUE(history.RemoveNode(*_scene, Below(badge, "Dot")));
            changed.AddComponent(New<ClickableComponent>());
            changed.RemoveComponent("ClipRectComponent"_intern);
            AddPlain(changed, "Star");
            changed.RemoveChild(&Below(changed, "Dot"));

            for (const char* label : {"ClickableComponent added", "ClipRectComponent removed", "child Star added", "child Dot removed"}) {
                SCOPED_TRACE(label);
                EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(badge, label), history.GetJournal()));
                EXPECT_FALSE(InstanceOverrides::IsEdited(ItemOf(changed, label), history.GetJournal())) << "written by code";
            }
        }

        TEST_F(InstanceOverridesTest, ANodeThatMovedIsRemovedByNameAtItsOldParentAndAddedByIdAtTheNewOne) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& badge = Node("Badge");
            SceneNode& dot = Below(badge, "Dot");
            SceneNode& pin = Below(badge, "Pin");
            const uint64_t badgeId = badge.GetRuntimeId();
            ASSERT_TRUE(history.MoveNode(*_scene, dot, &pin));

            const EditJournal& journal = history.GetJournal();
            EXPECT_TRUE(journal.Has(EditKey::OfChildRemoved(badgeId, "Dot"_intern)));
            EXPECT_TRUE(journal.Has(EditKey::OfChildAdded(pin.GetRuntimeId(), dot.GetRuntimeId())));
            EXPECT_FALSE(journal.Has(EditKey::OfChildAdded(badgeId, dot.GetRuntimeId())));
            EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(badge, "child Dot removed"), journal));
            EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(badge, "child Pin/Dot added"), journal));
        }

        TEST_F(InstanceOverridesTest, ACopyOfANodeIsAChildAddedByAPerson) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& badge = Node("Badge");
            const IntrusivePtr<SceneNode> copy = history.DuplicateNode(*_scene, Below(badge, "Dot"));
            ASSERT_NE(copy, nullptr);

            EXPECT_TRUE(history.GetJournal().Has(EditKey::OfChildAdded(badge.GetRuntimeId(), copy->GetRuntimeId())));
        }

        TEST_F(InstanceOverridesTest, ElementsAndPartsOfACanvasDoneThroughTheHistoryAreEditedAndTheSameInCodeAreNot) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& screen = Node("Screen");
            ElementOf(screen, 0).AddChild("ByCode"_intern);
            EXPECT_FALSE(InstanceOverrides::IsEdited(ItemOf(screen, "UICanvasComponent Plate/ByCode element added"), history.GetJournal()));

            AddElement(screen, "elements[0].children", {}, "Extra");
            ASSERT_TRUE(history.InsertListElement(*_scene, CanvasOf(screen), "elements[0].children[0].components", {}, "UIImageComponent").has_value());
            RemoveElement(screen, "elements[0].children[1].components", 0);

            for (const char* label :
                 {"UICanvasComponent Plate/Extra element added", "UICanvasComponent Plate/Seat UIImageComponent added", "UICanvasComponent Plate/Picture UIImageComponent removed"}) {
                SCOPED_TRACE(label);
                EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(screen, label), history.GetJournal()));
            }
            // The cost of keying by the component, which an element renamed after it is added would otherwise escape: the elements code added to that canvas count too
            EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(screen, "UICanvasComponent Plate/ByCode element added"), history.GetJournal()));
        }

        TEST_F(InstanceOverridesTest, ARemovedElementOfACanvasIsEditedWhenAPersonRemovedIt) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& screen = Node("Screen");
            RemoveElement(screen, "elements[0].children", 0);

            EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(screen, "UICanvasComponent Plate/Seat element removed"), history.GetJournal()));
        }

        TEST_F(InstanceOverridesTest, AFieldEditOfACanvasIsNoEditOfItsElementLists) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& screen = Node("Screen");
            ElementOf(screen, 0).AddChild("ByCode"_intern);
            SceneEditCapture capture;
            IComponent* const edited[] = {&CanvasOf(screen)};
            history.BeginEdit(*_scene, capture, edited);
            ElementOf(screen, 0).blocksInput = true;
            ASSERT_TRUE(history.CommitEdit(*_scene, capture, "Edit"));

            EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(screen, "UICanvasComponent Plate.blocksInput"), history.GetJournal()));
            EXPECT_FALSE(InstanceOverrides::IsEdited(ItemOf(screen, "UICanvasComponent Plate/ByCode element added"), history.GetJournal()));
        }

        TEST_F(InstanceOverridesTest, AWholeComponentIsEditedWhenItsComponentOrItsElementListsAre) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& twins = Node("Twins");
            ElementOf(twins, 1).blocksInput = true;
            const InstanceOverride whole = ItemOf(twins, "UICanvasComponent as a whole");
            EXPECT_FALSE(InstanceOverrides::IsEdited(whole, history.GetJournal()));

            EditJournal journal;
            journal.Add(EditKey::OfComponent(twins.GetRuntimeId(), "UICanvasComponent", 0));
            EXPECT_TRUE(InstanceOverrides::IsEdited(whole, journal));

            AddElement(twins, "elements", {}, "Extra");
            EXPECT_TRUE(InstanceOverrides::IsEdited(ItemOf(twins, "UICanvasComponent as a whole"), history.GetJournal()));
        }

        TEST_F(InstanceOverridesTest, UndoTakesTheKeyOfEveryKindOutAndRedoPutsItBack) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& badge = Node("Badge");
            SceneNode& screen = Node("Screen");
            const auto expectFollows = [&](const char* what, auto&& make) {
                SCOPED_TRACE(what);
                history.Clear();
                history.Bind(*_scene);
                ASSERT_TRUE(make());
                ASSERT_GT(history.GetJournal().Count(), 0u);
                const size_t keys = history.GetJournal().Count();
                ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
                EXPECT_EQ(history.GetJournal().Count(), 0u);
                ASSERT_EQ(history.Redo(*_scene), EditResult::Applied);
                EXPECT_EQ(history.GetJournal().Count(), keys);
                ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
            };
            expectFollows("component added", [&] { return history.AddComponent(*_scene, badge, New<ClickableComponent>()); });
            expectFollows("component removed", [&] { return history.RemoveComponent(*_scene, badge, "ClipRectComponent"); });
            expectFollows("child added", [&] { return history.AddNode(*_scene, "Star"_intern, &badge) != nullptr; });
            expectFollows("child removed", [&] { return history.RemoveNode(*_scene, Below(badge, "Dot")); });
            expectFollows("child moved", [&] { return history.MoveNode(*_scene, Below(badge, "Dot"), &Below(badge, "Pin")); });
            expectFollows("element added", [&] {
                AddElement(screen, "elements[0].children", {}, "Extra");
                return true;
            });
            expectFollows("element removed", [&] {
                RemoveElement(screen, "elements[0].children", 0);
                return true;
            });
        }

        TEST_F(InstanceOverridesTest, ARevertOfEveryKindLeavesNoKeyWhateverIsUndoneAndRedoneAfterwards) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& badge = Node("Badge");
            SceneNode& screen = Node("Screen");
            const auto expectNoKey = [&](const char* label, SceneNode& node, auto&& make) {
                SCOPED_TRACE(label);
                history.Clear();
                history.Bind(*_scene);
                ASSERT_TRUE(make());
                ASSERT_GT(history.GetJournal().Count(), 0u);
                ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf(node, label)));
                EXPECT_EQ(history.GetJournal().Count(), 0u);
                // Back through the edit and forward again: the revert is redone last and forgets what the edit's redo put back
                ASSERT_EQ(history.JumpTo(*_scene, 0), EditResult::Applied);
                EXPECT_EQ(history.GetJournal().Count(), 0u);
                ASSERT_EQ(history.JumpTo(*_scene, history.GetSteps().GetStepCount()), EditResult::Applied);
                EXPECT_EQ(history.GetJournal().Count(), 0u);
            };
            expectNoKey("ClickableComponent added", badge, [&] { return history.AddComponent(*_scene, badge, New<ClickableComponent>()); });
            expectNoKey("ClipRectComponent removed", badge, [&] { return history.RemoveComponent(*_scene, badge, "ClipRectComponent"); });
            expectNoKey("child Star added", badge, [&] { return history.AddNode(*_scene, "Star"_intern, &badge) != nullptr; });
            expectNoKey("child Dot removed", badge, [&] { return history.RemoveNode(*_scene, Below(badge, "Dot")); });
            expectNoKey("UICanvasComponent Plate/Extra element added", screen, [&] {
                AddElement(screen, "elements[0].children", {}, "Extra");
                return true;
            });
            expectNoKey("UICanvasComponent Plate/Seat element removed", screen, [&] {
                RemoveElement(screen, "elements[0].children", 0);
                return true;
            });
            expectNoKey("UICanvasComponent Plate/Picture UIImageComponent removed", screen, [&] {
                RemoveElement(screen, "elements[0].children[1].components", 0);
                return true;
            });
        }

    }  // namespace

}  // namespace BECore::Tests
