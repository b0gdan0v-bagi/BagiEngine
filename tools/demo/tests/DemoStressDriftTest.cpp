#include <BECore/Config/XmlDocument.h>
#include <Common/EngineEnvironment.h>
#include <Common/TestFiles.h>
#include <Demo/DemoNames.h>
#include <gtest/gtest.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kStressSceneFile = "config/SceneConfig.xml";
        constexpr const char* kScenesElement = "scenes";
        constexpr const char* kSceneElement = "scene";
        constexpr const char* kNodesElement = "nodes";
        constexpr const char* kComponentsElement = "components";
        constexpr const char* kNameAttribute = "name";
        constexpr const char* kTypeAttribute = "type";
        constexpr const char* kRefAttribute = "ref";
        constexpr const char* kPanelRef = "nodes/StressPanel";
        constexpr const char* kSwitcherRef = "nodes/SceneSwitcher";
        // The one attribute the demo's copy has and BagiStress's has not: it makes the entity nodes of `StressEntities` draw a marker, which BagiStress leaves
        // undrawn so that its benchmarks measure the update alone
        // and likewise `meshes="true"` makes `StressPhysics3DComponent` draw its objects, which BagiStress measures without
        constexpr const char* kMarkersComponent = "StressEntitiesComponent";
        constexpr const char* kMarkersAttribute = "markers";
        constexpr const char* kMeshesComponent = "StressPhysics3DComponent";
        constexpr const char* kMeshesAttribute = "meshes";
        constexpr const char* kMarkersValue = "true";
        constexpr const char* kStressSource = "tools/stress/config/SceneConfig.xml";
        // Files that BagiStress and BagiDemo both ship, relative to the `assets` folder of each
        constexpr const char* kCopiedAssets[] = {"models/crowd_figure.glb",      "models/physics_gem.glb",     "models/physics_floor.glb", "models/vegetation_grass.glb",
                                                 "models/vegetation_flower.glb", "models/vegetation_tree.glb", "ui/stress_rmlui.rml",      "ui/stress_rmlui.rcss"};

        Path EngineTool(const char* tool) {
            return Path(BagiContentRoots::kEngine) / "tools" / tool;
        }

        /// What names an element in a path: the node's name, else its component's type, else the node file it refers to, else its tag; nothing for
        /// the lists `nodes` and `components`, which only hold the elements a reader thinks of as the path
        String Label(pugi::xml_node element) {
            const StringView tag = element.name();
            if (tag == kNodesElement || tag == kComponentsElement) {
                return {};
            }
            for (const char* attribute : {kNameAttribute, kTypeAttribute, kRefAttribute}) {
                if (const pugi::xml_attribute value = element.attribute(attribute)) {
                    return String(value.value());
                }
            }
            return String(element.name());
        }

        /// A node the demo adds to the copy of a stress scene: the state its count lives in, the panel and the dropdown
        bool IsAddedByDemo(pugi::xml_node element) {
            const StringView name = element.attribute(kNameAttribute).value();
            const StringView ref = element.attribute(kRefAttribute).value();
            return name == DemoStressNames::stateNode.View() || ref == kPanelRef || ref == kSwitcherRef;
        }

        /// The attribute `markers="true"` of a StressEntitiesComponent and `meshes="true"` of a StressPhysics3DComponent: only those pairs, on no other component and with no other name or value
        bool IsMarkersOfTheDemo(pugi::xml_node element, pugi::xml_attribute attribute) {
            const StringView type = element.attribute(kTypeAttribute).value();
            const bool named = (type == kMarkersComponent && StringView(attribute.name()) == kMarkersAttribute) || (type == kMeshesComponent && StringView(attribute.name()) == kMeshesAttribute);
            return named && StringView(attribute.value()) == kMarkersValue;
        }

        /// The children of @p element that are elements, and for the `nodes` of a scene (when @p skipAdded) without the three nodes the demo adds
        Vector<pugi::xml_node> Elements(pugi::xml_node element, bool skipAdded) {
            Vector<pugi::xml_node> elements;
            const bool sceneNodes = element.name() == StringView(kNodesElement) && element.parent().name() == StringView(kSceneElement);
            for (pugi::xml_node child : element.children()) {
                if (child.type() == pugi::node_element && !(skipAdded && sceneNodes && IsAddedByDemo(child))) {
                    elements.push_back(child);
                }
            }
            return elements;
        }

        String Trimmed(const char* text) {
            StringView view = text;
            while (!view.empty() && (view.front() == ' ' || view.front() == '\t' || view.front() == '\r' || view.front() == '\n')) {
                view.remove_prefix(1);
            }
            while (!view.empty() && (view.back() == ' ' || view.back() == '\t' || view.back() == '\r' || view.back() == '\n')) {
                view.remove_suffix(1);
            }
            return String(view);
        }

        String Join(const String& path, const String& label) {
            if (label.empty() || path.empty()) {
                return path.empty() ? label : path;
            }
            return path + "/" + label;
        }

        /**
         * The first place where @p stress and @p copy differ as whole subtrees, as `<path>: <what>`, or nothing when they are equal. The path is made of
         * the labels of the elements from the scene down (`Field/StressSpritesComponent@count`); the order of attributes, comments and whitespace do not
         * count, the order of children does. @p copy has no node of the demo's three (IsAddedByDemo) when the elements are the nodes of a scene.
         */
        String FirstDifference(pugi::xml_node stress, pugi::xml_node copy, const String& path) {
            if (StringView(stress.name()) != StringView(copy.name())) {
                return Format("{}: element <{}> in {}, <{}> in the demo's copy", path, stress.name(), kStressSource, copy.name());
            }
            for (pugi::xml_attribute attribute : stress.attributes()) {
                const pugi::xml_attribute other = copy.attribute(attribute.name());
                if (!other) {
                    return Format("{}@{}: \"{}\" in {}, no such attribute in the demo's copy", path, attribute.name(), attribute.value(), kStressSource);
                }
                if (StringView(attribute.value()) != StringView(other.value())) {
                    return Format("{}@{}: \"{}\" in {}, \"{}\" in the demo's copy", path, attribute.name(), attribute.value(), kStressSource, other.value());
                }
            }
            for (pugi::xml_attribute attribute : copy.attributes()) {
                if (!stress.attribute(attribute.name()) && !IsMarkersOfTheDemo(copy, attribute)) {
                    return Format("{}@{}: no such attribute in {}, \"{}\" in the demo's copy", path, attribute.name(), kStressSource, attribute.value());
                }
            }
            if (Trimmed(stress.child_value()) != Trimmed(copy.child_value())) {
                return Format("{}: the text differs", path);
            }
            const Vector<pugi::xml_node> stressChildren = Elements(stress, false);
            const Vector<pugi::xml_node> copyChildren = Elements(copy, true);
            for (size_t i = 0; i < stressChildren.size() || i < copyChildren.size(); ++i) {
                if (i >= copyChildren.size()) {
                    return Format("{}: only in {}", Join(path, Label(stressChildren[i])), kStressSource);
                }
                if (i >= stressChildren.size()) {
                    return Format("{}: only in the demo's copy", Join(path, Label(copyChildren[i])));
                }
                const String difference = FirstDifference(stressChildren[i], copyChildren[i], Join(path, Label(stressChildren[i])));
                if (!difference.empty()) {
                    return difference;
                }
            }
            return {};
        }

        /// FirstDifference of two `scene` elements, the scene's own attributes included; the path starts empty
        String SceneDifference(pugi::xml_node stressScene, pugi::xml_node demoScene) {
            return FirstDifference(stressScene, demoScene, String());
        }

        pugi::xml_node FindScene(pugi::xml_node root, StringView name) {
            for (pugi::xml_node scene : root.child(kScenesElement).children(kSceneElement)) {
                if (StringView(scene.attribute(kNameAttribute).value()) == name) {
                    return scene;
                }
            }
            return {};
        }

        /// A scene of two XML strings, the demo's copy first
        class SceneOfText {
        public:
            explicit SceneOfText(StringView text) {
                EXPECT_TRUE(_document.LoadFromString(text));
            }

            pugi::xml_node Scene() const {
                return _document.GetRoot().GetPugiNode();
            }

        private:
            XmlDocument _document;
        };

        constexpr StringView kSource = "<scene name=\"S\" viewWidth=\"1920\" viewHeight=\"1080\">"
                                       "<nodes>"
                                       "<node name=\"Field\"><components><!-- a comment --><component type=\"StressSpritesComponent\" count=\"3\" mode=\"a\" /></components></node>"
                                       "<node name=\"Run\"><components><component type=\"StressRunComponent\" /></components></node>"
                                       "</nodes>"
                                       "</scene>";

    }  // namespace

    /**
     * The stress scenes of BagiDemo's `config/SceneConfig.xml` and the asset files they use are copies of those of BagiStress (a game has one scene
     * file and each program mounts its own `assets`, so neither can refer to the other). BagiStress's `config/SceneConfig.xml` and `assets/` are the
     * source: this fails until the demo's copy equals them again. The demo adds only the node `StressState` and the references to `nodes/StressPanel`
     * and `nodes/SceneSwitcher` to each scene, and `markers="true"` on the `StressEntitiesComponent`.
     */
    class DemoStressDriftTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            BECore::Tests::EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(DemoStressDriftTest, TheStressScenesOfTheDemoAreCopiesOfBagiStressesScenes) {
        XmlDocument stressDocument;
        XmlDocument demoDocument;
        const Path stressFile = EngineTool("stress") / kStressSceneFile;
        const Path demoFile = EngineTool("demo") / kStressSceneFile;
        ASSERT_TRUE(stressDocument.LoadFromFile(stressFile)) << stressFile.CStr();
        ASSERT_TRUE(demoDocument.LoadFromFile(demoFile)) << demoFile.CStr();
        const pugi::xml_node stressRoot = stressDocument.GetRoot().GetPugiNode();
        const pugi::xml_node demoRoot = demoDocument.GetRoot().GetPugiNode();

        for (pugi::xml_node scene : stressRoot.child(kScenesElement).children(kSceneElement)) {
            const char* const name = scene.attribute(kNameAttribute).value();
            EXPECT_NE(DemoStressNames::Find(PoolString::Intern(name)), nullptr)
                << "BagiStress has the scene " << name << " and DemoStressNames has no row for it: copy it into tools/demo/config/SceneConfig.xml and add the row";
        }

        for (const DemoStressScene& row : DemoStressNames::scenes) {
            const pugi::xml_node source = FindScene(stressRoot, row.scene);
            const pugi::xml_node copy = FindScene(demoRoot, row.scene);
            ASSERT_TRUE(copy) << "the demo's scene file has no scene " << String(row.scene).c_str();
            ASSERT_TRUE(source) << String(row.scene).c_str() << " is in DemoStressNames but " << kStressSource << " has no such scene";
            const String difference = SceneDifference(source, copy);
            EXPECT_TRUE(difference.empty()) << "Scene " << String(row.scene).c_str() << " of tools/demo/config/SceneConfig.xml differs from its source at " << difference.c_str() << "\n"
                                            << kStressSource << " is the source: change the demo's copy to match (the demo adds only StressState, " << kPanelRef << ", " << kSwitcherRef << " and "
                                            << kMarkersAttribute << " of " << kMarkersComponent << ")";
        }
    }

    TEST_F(DemoStressDriftTest, TheCopiedAssetsEqualTheOnesOfBagiStressByteForByte) {
        for (const char* asset : kCopiedAssets) {
            const Vector<uint8_t> source = BECore::Tests::ReadFileBytes(EngineTool("stress") / "assets" / asset);
            const Vector<uint8_t> copy = BECore::Tests::ReadFileBytes(EngineTool("demo") / "assets" / asset);
            ASSERT_FALSE(source.empty()) << asset;
            EXPECT_TRUE(source == copy) << "tools/demo/assets/" << asset << " differs from tools/stress/assets/" << asset << ", the source: copy the source over it";
        }
    }

    TEST_F(DemoStressDriftTest, ComparisonIgnoresTheOrderOfAttributesCommentsAndWhitespace) {
        const SceneOfText source(kSource);
        const SceneOfText copy("<scene viewHeight=\"1080\" name=\"S\" viewWidth=\"1920\">\n"
                               "  <nodes>\n"
                               "    <node name=\"Field\">\n      <components>\n        <component mode=\"a\" count=\"3\" type=\"StressSpritesComponent\" />\n      </components>\n    </node>\n"
                               "    <!-- the copy has its own comment -->\n"
                               "    <node name=\"Run\"><components><component type=\"StressRunComponent\" /></components></node>\n"
                               "  </nodes>\n"
                               "</scene>");
        EXPECT_EQ(SceneDifference(source.Scene(), copy.Scene()), String());
    }

    TEST_F(DemoStressDriftTest, ComparisonLeavesOutTheThreeNodesTheDemoAdds) {
        const SceneOfText source(kSource);
        const SceneOfText copy("<scene name=\"S\" viewWidth=\"1920\" viewHeight=\"1080\">"
                               "<nodes>"
                               "<node name=\"Field\"><components><component type=\"StressSpritesComponent\" count=\"3\" mode=\"a\" /></components></node>"
                               "<node name=\"Run\"><components><component type=\"StressRunComponent\" /></components></node>"
                               "<node name=\"StressState\"><components><component type=\"StressStateComponent\" count=\"3\" /></components></node>"
                               "<node ref=\"nodes/StressPanel\" />"
                               "<node ref=\"nodes/SceneSwitcher\" />"
                               "</nodes>"
                               "</scene>");
        EXPECT_EQ(SceneDifference(source.Scene(), copy.Scene()), String());
    }

    TEST_F(DemoStressDriftTest, ADifferentAttributeIsNamedByItsPathAndTheSourceIsSaid) {
        const SceneOfText source(kSource);
        const SceneOfText copy("<scene name=\"S\" viewWidth=\"1920\" viewHeight=\"1080\">"
                               "<nodes>"
                               "<node name=\"Field\"><components><component type=\"StressSpritesComponent\" count=\"4\" mode=\"a\" /></components></node>"
                               "<node name=\"Run\"><components><component type=\"StressRunComponent\" /></components></node>"
                               "</nodes>"
                               "</scene>");
        const String difference = SceneDifference(source.Scene(), copy.Scene());
        EXPECT_TRUE(difference.find("Field/StressSpritesComponent@count") != String::npos) << difference.c_str();
        EXPECT_TRUE(difference.find(kStressSource) != String::npos) << difference.c_str();
    }

    TEST_F(DemoStressDriftTest, TheMarkersOfTheEntitiesComponentAreAllowedAndNothingElseLikeThem) {
        const SceneOfText source("<scene name=\"S\"><nodes><node name=\"Field\"><components>"
                                 "<component type=\"StressEntitiesComponent\" />"
                                 "</components></node></nodes></scene>");
        const auto sceneWith = [](const char* component) { return Format("<scene name=\"S\"><nodes><node name=\"Field\"><components>{}</components></node></nodes></scene>", component); };

        const SceneOfText allowed(sceneWith("<component type=\"StressEntitiesComponent\" markers=\"true\" />"));
        EXPECT_EQ(SceneDifference(source.Scene(), allowed.Scene()), String());

        const SceneOfText otherAttribute(sceneWith("<component type=\"StressEntitiesComponent\" speed=\"true\" />"));
        EXPECT_TRUE(SceneDifference(source.Scene(), otherAttribute.Scene()).find("Field/StressEntitiesComponent@speed") != String::npos);

        const SceneOfText otherValue(sceneWith("<component type=\"StressEntitiesComponent\" markers=\"false\" />"));
        EXPECT_TRUE(SceneDifference(source.Scene(), otherValue.Scene()).find("@markers") != String::npos);

        const SceneOfText sourceOfOther("<scene name=\"S\"><nodes><node name=\"Field\"><components>"
                                        "<component type=\"StressSpritesComponent\" />"
                                        "</components></node></nodes></scene>");
        const SceneOfText otherComponent(sceneWith("<component type=\"StressSpritesComponent\" markers=\"true\" />"));
        EXPECT_TRUE(SceneDifference(sourceOfOther.Scene(), otherComponent.Scene()).find("Field/StressSpritesComponent@markers") != String::npos);
    }

    TEST_F(DemoStressDriftTest, ASceneAttributeCountsToo) {
        const SceneOfText source(kSource);
        const SceneOfText copy("<scene name=\"S\" viewWidth=\"1280\" viewHeight=\"1080\">"
                               "<nodes>"
                               "<node name=\"Field\"><components><component type=\"StressSpritesComponent\" count=\"3\" mode=\"a\" /></components></node>"
                               "<node name=\"Run\"><components><component type=\"StressRunComponent\" /></components></node>"
                               "</nodes>"
                               "</scene>");
        EXPECT_TRUE(SceneDifference(source.Scene(), copy.Scene()).find("@viewWidth") != String::npos);
    }

    TEST_F(DemoStressDriftTest, AMissingChildAndAnExtraNodeAreNamed) {
        const SceneOfText source(kSource);
        const SceneOfText missing("<scene name=\"S\" viewWidth=\"1920\" viewHeight=\"1080\">"
                                  "<nodes>"
                                  "<node name=\"Field\"><components><component type=\"StressSpritesComponent\" count=\"3\" mode=\"a\" /></components></node>"
                                  "</nodes>"
                                  "</scene>");
        const String missingDifference = SceneDifference(source.Scene(), missing.Scene());
        EXPECT_TRUE(missingDifference.find("Run: only in") != String::npos) << missingDifference.c_str();

        const SceneOfText extra("<scene name=\"S\" viewWidth=\"1920\" viewHeight=\"1080\">"
                                "<nodes>"
                                "<node name=\"Field\"><components><component type=\"StressSpritesComponent\" count=\"3\" mode=\"a\" /></components></node>"
                                "<node name=\"Run\"><components><component type=\"StressRunComponent\" /></components></node>"
                                "<node name=\"Extra\" />"
                                "</nodes>"
                                "</scene>");
        const String extraDifference = SceneDifference(source.Scene(), extra.Scene());
        EXPECT_TRUE(extraDifference.find("Extra: only in the demo's copy") != String::npos) << extraDifference.c_str();
    }

}  // namespace BECore::Demo::Tests
