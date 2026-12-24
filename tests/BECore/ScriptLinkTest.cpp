// The links of a script's `node` and `nodes` fields (BECore/Scripting/CLAUDE.md, "Script fields") over a scene: what keeps them, what a copy does to
// them and how a broken one is said

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr StringView kLinkScript = R"lua(return { fields = { door = { type = "node" }, spots = { type = "nodes" } } })lua";

        constexpr StringView kRenamedScript = R"lua(return { fields = { gate = { type = "node" } } })lua";

        class ScriptLinkTest : public ScriptSceneTest {
        protected:
            ScriptLinkTest() : ScriptSceneTest("slinks") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                WriteFile(_dir / "links.luau", kLinkScript);
                WriteFile(_dir / "renamed.luau", kRenamedScript);
            }

            /// A node with a ScriptComponent of @p script that holds the `<item>` elements @p values, and whatever @p children it has
            String Linker(StringView name, StringView values = {}, StringView children = {}, const char* script = "links.luau") const {
                return Format(R"(<node name="{}"><components><component type="ScriptComponent" script="{}"><values>{}</values></component></components><children>{}</children></node>)", name,
                              VirtualPath(script), values, children);
            }

            static String Door(StringView id) {
                return Format(R"(<item name="door" type="node" value="{}"/>)", id);
            }

            static String Spots(std::initializer_list<StringView> ids) {
                String items;
                for (const StringView id : ids) {
                    items += Format(R"(<item value="{}"/>)", id);
                }
                return Format(R"(<item name="spots" type="nodes" value=""><items>{}</items></item>)", items);
            }

            /// The scene `Main` of the node elements @p nodes, `<node ref>` ones read from `config/` of the test's folder
            void Open(StringView nodes) {
                const String text = Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes);
                ASSERT_TRUE(_doc.load_string(text.c_str()));
                _manager = LoadSceneManager(XmlNode{_doc.document_element()}, MakeDirectoryNodeLoader(_dir / "config"));
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
            }

            SceneNode& At(StringView path) {
                SceneNode* node = &_scene->GetRootNode();
                while (!path.empty()) {
                    const size_t slash = path.find('/');
                    node = &Require(FindNodeBelow(*node, path.substr(0, slash)));
                    path.remove_prefix(slash == StringView::npos ? path.size() : slash + 1);
                }
                return *node;
            }

            static ScriptComponent& ScriptOf(SceneNode& node) {
                return Require(node.GetComponent<ScriptComponent>().Get());
            }

            /// The text @p path (`door`, `spots[1]`) of the values of the script of @p node holds
            static String Link(SceneNode& node, StringView path) {
                const auto read = GetProperty(TypedRef::Of(ScriptOf(node)), Format("values.{}", path));
                EXPECT_TRUE(read.has_value()) << (read.has_value() ? "" : read.error().message.c_str());
                const String* const text = read.has_value() ? std::get_if<String>(&*read) : nullptr;
                return text != nullptr ? *text : String("no text");
            }

            /// The node the link at @p path of the script of @p node names, null when it names none
            static SceneNode* Target(SceneNode& node, StringView path) {
                const String text = Link(node, path);
                return FindReferencedNode(node, StringView(text));
            }

            static String Declared(SceneNode& node) {
                String json;
                JsonWriter writer{json};
                JsonStreamSerializer serializer{writer};
                serializer.BeginObject("Report");
                Ser::Save(serializer, ScriptOf(node)._declared, "declared");
                serializer.EndObject();
                serializer.Finish();
                return json;
            }

            static String Warning(SceneNode& node) {
                String text;
                ScriptOf(node)._warning.Collect(text);
                return text;
            }

            /// "node|component|field|message" of each reference finding of a content check of the scene
            Vector<String> CheckScene() {
                ContentFindings findings;
                ValidateSceneContent(*_scene, {}, findings);
                return Briefs(findings.TakeKept());
            }

            static Vector<String> Briefs(const Vector<ContentFinding>& findings) {
                Vector<String> briefs;
                for (const ContentFinding& finding : findings) {
                    if (finding.kind == ContentFindingKind::Reference) {
                        briefs.push_back(Format("{}|{}|{}|{}", finding.node, finding.component, finding.field, finding.message));
                    }
                }
                return briefs;
            }

            pugi::xml_document _doc;
            Scene* _scene = nullptr;
        };

    }  // namespace

    TEST_F(ScriptLinkTest, ARenameAndANewParentKeepTheLinks) {
        ASSERT_NO_FATAL_FAILURE(Open(Linker("Button", Door("d1") + Spots({"d1"})) + R"(<node name="Door" refId="d1"/><node name="Hall"/>)"));
        SceneNode& button = At("Button");
        SceneNode& door = At("Door");

        door.SetName("Gate"_intern);
        ASSERT_TRUE(_scene->MoveNode(door, &At("Hall")));

        EXPECT_EQ(Target(button, "door"), &door);
        EXPECT_EQ(Target(button, "spots[0]"), &door);
        EXPECT_EQ(Warning(button), "");
        const String declared = Declared(button);
        EXPECT_TRUE(Has(declared, R"("name":"door","type":"node","value":"d1","set":true,"targets":[{"ref":"d1","path":"Hall/Gate"}])")) << declared.c_str();
        EXPECT_TRUE(Has(declared, R"("value":["d1"],"set":true,"targets":[{"ref":"d1","path":"Hall/Gate"}])")) << declared.c_str();
    }

    TEST_F(ScriptLinkTest, ACopyOfASubtreePointsItsInnerLinksAtTheCopyAndKeepsTheOuterOnes) {
        ASSERT_NO_FATAL_FAILURE(Open(Format(R"(<node name="Room"><children>{}<node name="Lamp" refId="in"/></children></node><node name="Sun" refId="out"/><node name="Store"/>)",
                                            Linker("Button", Door("in") + Spots({"out", "in"})))));

        const IntrusivePtr<SceneNode> duplicate = _scene->DuplicateNode(At("Room"));
        const IntrusivePtr<SceneNode> clone = _scene->CopyNode(At("Room"), At("Store"), Scene::kAppend, "Clone"_intern, &InternCopiedText);

        for (SceneNode* const copy : {duplicate.Get(), clone.Get()}) {
            ASSERT_NE(copy, nullptr);
            SceneNode& button = Require(FindNodeBelow(*copy, "Button"));
            SceneNode* const lamp = FindNodeBelow(*copy, "Lamp");
            EXPECT_NE(lamp, &At("Room/Lamp"));
            EXPECT_EQ(Target(button, "door"), lamp) << copy->GetName().CStr();
            EXPECT_EQ(Target(button, "spots[0]"), &At("Sun")) << copy->GetName().CStr();
            EXPECT_EQ(Target(button, "spots[1]"), lamp) << copy->GetName().CStr();
        }
        EXPECT_EQ(Target(At("Room/Button"), "door"), &At("Room/Lamp"));
    }

    TEST_F(ScriptLinkTest, ACopyOfTheTargetAloneLeavesTheLinks) {
        ASSERT_NO_FATAL_FAILURE(Open(Linker("Button", Door("d1")) + R"(<node name="Door" refId="d1"/>)"));

        ASSERT_NE(_scene->DuplicateNode(At("Door")), nullptr);

        EXPECT_EQ(Target(At("Button"), "door"), &At("Door"));
    }

    TEST_F(ScriptLinkTest, ALinkWrittenInANodeFileResolvesInsideEachInstance) {
        WriteFile(_dir / "config" / "nodes" / "Machine.xml",
                  Format(R"(<node contentVersion="{}" name="Machine"><components><component type="ScriptComponent" script="{}"><values>{}</values></component></components>)"
                         R"(<children><node name="Lamp" refId="lamp"/></children></node>)",
                         kContentVersion, VirtualPath("links.luau"), Door("lamp")));

        ASSERT_NO_FATAL_FAILURE(Open(R"(<node ref="nodes/Machine" name="Left"/><node ref="nodes/Machine" name="Right"/>)"));

        EXPECT_EQ(Target(At("Left"), "door"), &At("Left/Lamp"));
        EXPECT_EQ(Target(At("Right"), "door"), &At("Right/Lamp"));
    }

    TEST_F(ScriptLinkTest, ARemovedTargetIsSaidEverywhereAndTheUndoOfTheRemovalRestoresTheLink) {
        ASSERT_NO_FATAL_FAILURE(Open(Linker("Button", Door("d1") + Spots({"s1", "d1"})) + R"(<node name="Door" refId="d1"/><node name="Spot" refId="s1"/>)"));
        SceneEditHistory history;
        history.Bind(*_scene);
        EXPECT_TRUE(CheckScene().empty());

        ASSERT_TRUE(history.RemoveNode(*_scene, At("Door")));

        SceneNode& button = At("Button");
        EXPECT_EQ(Link(button, "door"), "d1");
        EXPECT_EQ(Warning(button), "field 'door': no node has the id 'd1'\nfield 'spots[1]': no node has the id 'd1'");
        const String declared = Declared(button);
        EXPECT_TRUE(Has(declared, R"("targets":[{"ref":"d1","missing":true}])")) << declared.c_str();
        EXPECT_TRUE(Has(declared, R"("targets":[{"ref":"s1","path":"Spot"},{"ref":"d1","missing":true}])")) << declared.c_str();
        const String script = Format("ScriptComponent '{}': ", VirtualPath("links.luau"));
        EXPECT_EQ(CheckScene(),
                  (Vector<String>{Format("Button|ScriptComponent|values.door|{}no node has the id 'd1'", script), Format("Button|ScriptComponent|values.spots[1]|{}no node has the id 'd1'", script)}));

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Target(At("Button"), "door"), &At("Door"));
        EXPECT_EQ(Warning(At("Button")), "");
        history.Clear();
    }

    TEST_F(ScriptLinkTest, ALoadLogsABrokenLinkWithItsNodeFieldAndId) {
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Open(Linker("Button", Door("gone"))));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Button'", "ScriptComponent.values.door:", "'gone'"}), 1u);
    }

    TEST_F(ScriptLinkTest, ACheckOfANodeFileReportsABrokenLinkOfAScriptField) {
        const String file = Format(R"(<node contentVersion="{}" name="Machine"><components><component type="ScriptComponent" script="{}"><values>{}</values></component></components></node>)",
                                   kContentVersion, VirtualPath("links.luau"), Door("gone"));
        ContentCheckSources sources;
        sources.references.files = &CoreManager::GetFileSystem();
        ContentFindings findings;
        ValidateNodeFileContent("nodes/Machine"_intern, StringView(file), sources, findings);

        EXPECT_EQ(Briefs(findings.TakeKept()), (Vector<String>{Format("|ScriptComponent|values.door|ScriptComponent '{}': no node has the id 'gone'", VirtualPath("links.luau"))}));
    }

    TEST_F(ScriptLinkTest, AnUnsetLinkIsSaidByTheWarningAndTheContentCheckWithItsScript) {
        WriteFile(_dir / "optional.luau", R"(return { fields = { door = { type = "node", optional = true }, spots = { type = "nodes", optional = true } } })");
        ASSERT_NO_FATAL_FAILURE(Open(Format("{}{}{}{}<node name=\"Door\" refId=\"d1\"/>", Linker("Bare"), Linker("Holes", Door("") + Spots({"d1", ""})), Linker("Free", {}, {}, "optional.luau"),
                                            Linker("Broken", Door("gone") + Spots({""}), {}, "optional.luau"))));

        EXPECT_EQ(Warning(At("Bare")), "field 'door': the link is not set\nfield 'spots': the link is not set");
        EXPECT_EQ(Warning(At("Holes")), "field 'door': the link is not set\nfield 'spots[1]': the link is not set");
        EXPECT_EQ(Warning(At("Free")), "");
        EXPECT_EQ(Warning(At("Broken")), "field 'door': no node has the id 'gone'") << "optional silences no broken link";

        ContentCheckSources sources;
        sources.references.files = &CoreManager::GetFileSystem();
        ContentFindings findings;
        ValidateSceneContent(*_scene, sources, findings);
        Vector<String> unset;
        for (const ContentFinding& finding : findings.TakeKept()) {
            if (finding.kind == ContentFindingKind::Component) {
                unset.push_back(Format("{}|{}|{}", finding.node, finding.field, finding.message));
            }
        }
        const String script = Format("ScriptComponent '{}': ", VirtualPath("links.luau"));
        EXPECT_EQ(unset, (Vector<String>{Format("Bare|values.door|{}field 'door': the link is not set", script), Format("Bare|values.spots|{}field 'spots': the link is not set", script),
                                         Format("Holes|values.door|{}field 'door': the link is not set", script), Format("Holes|values.spots|{}field 'spots[1]': the link is not set", script)}));
    }

    TEST_F(ScriptLinkTest, ACopyRepointsTheLinksThatNoFieldReadsAndNoCheckReportsThem) {
        // The script of one is missing, that of the other declares the field under another name now
        const String values = Door("in") + Spots({"in", "gone"});
        ASSERT_NO_FATAL_FAILURE(Open(
            Format(R"(<node name="Room"><children>{}{}<node name="Lamp" refId="in"/></children></node>)", Linker("Lost", values, {}, "missing.luau"), Linker("Renamed", values, {}, "renamed.luau"))));
        Vector<ReferenceProblem> problems;
        FindReferenceProblems(_scene->GetRootNode(), ReferenceCheck::Content, problems);
        EXPECT_TRUE(problems.empty()) << problems.front().message.c_str();

        const IntrusivePtr<SceneNode> copy = _scene->DuplicateNode(At("Room"));

        ASSERT_NE(copy, nullptr);
        SceneNode& lamp = Require(FindNodeBelow(*copy, "Lamp"));
        for (const StringView name : {"Lost", "Renamed"}) {
            SceneNode& node = Require(FindNodeBelow(*copy, name));
            EXPECT_EQ(Link(node, "unused[0].value"), String(lamp.GetRefId().CStr())) << String(name).c_str();
            EXPECT_EQ(Link(node, "unused[1].items[0]"), String(lamp.GetRefId().CStr())) << String(name).c_str();
            EXPECT_EQ(Link(node, "unused[1].items[1]"), "gone") << String(name).c_str();
        }
        EXPECT_EQ(Link(At("Room/Lost"), "unused[0].value"), "in");
    }

}  // namespace BECore::Tests
