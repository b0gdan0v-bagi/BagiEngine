#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/ContentValidateFixture.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/NullPropertyVisitor.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/JsonDoc.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPatrolFields = R"lua(
    speed = 80,
    greeting = "halt",
    loop = true,
    offset = vector.create(0, 16, 0),
    tint = { type = "color", default = "#ff8800" },
    range = { type = "number", default = 100, min = 0, max = 500 },
)lua";

        /// A script that declares @p fields and nothing else
        String FieldScript(StringView fields) {
            return Format("local S = {{ fields = {{{}}} }}\nreturn S\n", fields);
        }

        /// Scenes with script nodes, saved to and loaded from a SceneConfig of the test's own, under the methods a client writes them by
        class ScriptFieldComponentTest : public MountedFolderTest {
        protected:
            ScriptFieldComponentTest() : MountedFolderTest("sfields") {}

            void SetUp() override {
                MountedFolderTest::SetUp();
                _content = TestTempDirectory("BagiEngineScriptFieldContent");
                RemoveDirectory(_content);
                WriteScript("patrol.luau", kPatrolFields);
            }

            void TearDown() override {
                _history.Clear();
                _manager.Reset();
                RemoveDirectory(_content);
                MountedFolderTest::TearDown();
            }

            void WriteScript(const char* name, StringView fields) {
                WriteFile(_dir / name, FieldScript(fields));
            }

            String ScriptXml(StringView values = {}, const char* script = "patrol.luau") const {
                return Format(R"(<component type="ScriptComponent" script="{}">{}</component>)", VirtualPath(script), values.empty() ? String() : Format("<values>{}</values>", values));
            }

            static String Entry(StringView name, StringView type, StringView value) {
                return Format(R"(<item name="{}" type="{}" value="{}"/>)", name, type, value);
            }

            String NodeXml(StringView name, StringView values = {}) const {
                return Format(R"(<node name="{}"><components>{}</components></node>)", name, ScriptXml(values));
            }

            /// Writes SceneConfig with @p nodes and loads it
            void Start(StringView nodes) {
                WriteFile(_content / "config" / "SceneConfig.xml",
                          Format(R"(<SceneManager contentVersion="{}"><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", kContentVersion, nodes));
                _fileSystem.AddContentRoot(_content);
                _fileSystem.Initialize();
                _configs.Initialize();
                Load();
                RegisterSceneControl(_service, [this] { return _scene; }, {}, &_history);
                RegisterSceneSaveControl(_service, [this] { return _scene; }, [this] { return &_configs; });
                RegisterSceneSnapshotControl(_service, [this] { return _scene; });
                RegisterScenePutControl(_service, [this] { return _scene; }, [] { return true; }, _history);
                RegisterSceneStructureControl(_service, [this] { return _scene; }, [] { return true; }, _history);
                RegisterSceneComponentsControl(_service, [this] { return _scene; }, _history);
                RegisterSceneListsControl(_service, [this] { return _scene; }, _history);
                RegisterSceneUndoControl(_service, [this] { return _scene; }, _history);
            }

            void Load() {
                _history.Clear();
                _manager.Reset();
                _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
            }

            /// Saves and loads the scene anew, as a restart of the editor does: the script files are read again
            void Reload() {
                const ControlReply saved = Call("scene_save");
                ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
                Load();
            }

            String SavedFile() const {
                return ReadFile(_content / "config" / "SceneConfig.xml");
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            ControlReply Set(StringView node, StringView path, StringView value) {
                return Call("scene_set", Format(R"({{"node":"{}","component":"ScriptComponent","path":"{}","value":{}}})", node, path, value));
            }

            /// The value `scene_get` answers for @p path, as it stands in the answer
            String Get(StringView node, StringView path) {
                const ControlReply reply = Call("scene_get", Format(R"({{"node":"{}","component":"ScriptComponent","path":"{}"}})", node, path));
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "value");
            }

            /// Every field of the component of @p node as `scene_get` shows it
            ControlReply Fields(StringView node) {
                return Call("scene_get", Format(R"({{"node":"{}","component":"ScriptComponent"}})", node));
            }

            String Snapshot(StringView node) {
                const ControlReply reply = Call("scene_snapshot", Format(R"({{"node":"{}"}})", node));
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "snapshot");
            }

            ControlReply Put(StringView node, StringView snapshot) {
                return Call("scene_put", Format(R"({{"node":"{}","snapshot":{}}})", node, snapshot));
            }

            ScriptComponent& Script(StringView node) {
                return Require(Require(FindNodeBelow(_scene->GetRootNode(), node)).GetComponent<ScriptComponent>());
            }

            static bool Has(const String& text, StringView part) {
                return StringView(text.data(), text.size()).find(part) != StringView::npos;
            }

            Path _content;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            ControlService _service;
            SceneEditHistory _history;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
        };

        TEST_F(ScriptFieldComponentTest, ASaveHoldsOnlyWhatWasWritten) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A")));

            ASSERT_TRUE(Set("A", "values.speed", "120").IsOk());
            ASSERT_NO_FATAL_FAILURE(Reload());

            const String file = SavedFile();
            EXPECT_TRUE(Has(file, "speed")) << file.c_str();
            EXPECT_FALSE(Has(file, "greeting")) << file.c_str();
            EXPECT_FALSE(Has(file, "declared")) << file.c_str();
            EXPECT_FALSE(Has(file, "warning")) << file.c_str();
            EXPECT_EQ(Get("A", "values.speed"), "120.0");
            EXPECT_EQ(Get("A", "values.greeting"), R"("halt")");
        }

        TEST_F(ScriptFieldComponentTest, ASceneGetShowsWhatCanBeSetAndAWriteByPathKeepsTheRules) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A")));

            const ControlReply all = Fields("A");
            const String declared = RawOf(MemberOf(all.Result(), "fields"), "declared");
            EXPECT_TRUE(Has(declared, R"({"name":"speed","set":false,"type":"number","value":"80"})")) << declared.c_str();
            EXPECT_TRUE(Has(declared, R"("name":"tint","set":false,"type":"color","value":"#FF8800")")) << declared.c_str();

            EXPECT_EQ(Set("A", "values.nope", "1").ErrorCode(), "not_found");
            EXPECT_EQ(Set("A", "values.range", "600").ErrorCode(), "out_of_range");
            EXPECT_EQ(Set("A", "values.speed", R"("fast")").ErrorCode(), "type_mismatch");
            EXPECT_TRUE(Script("A")._values.GetEntries().empty());

            ASSERT_TRUE(Set("A", "values.offset.x", "3").IsOk());
            ASSERT_TRUE(Set("A", "values.tint", R"("#00ff00")").IsOk());
            EXPECT_EQ(Get("A", "values.offset.y"), "16.0");
            EXPECT_EQ(Get("A", "values.tint.g"), "255");
            const String after = RawOf(MemberOf(Fields("A").Result(), "fields"), "declared");
            EXPECT_TRUE(Has(after, R"("name":"offset","set":true,"type":"vector","value":"3,16,0")")) << after.c_str();
        }

        TEST_F(ScriptFieldComponentTest, TheDeclaredListHasTheLimitsAndAVectorIsSetByTheTextItShows) {
            WriteScript("patrol.luau", R"lua(
    speed = { type = "number", default = 80, min = 0, max = 500, tooltip = "units per second" },
    door = { type = "node", optional = true },
    offset = vector.create(0, 16, 0),
)lua");
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A")));

            const String declared = RawOf(MemberOf(Fields("A").Result(), "fields"), "declared");
            EXPECT_TRUE(Has(declared, R"({"max":500.0,"min":0.0,"name":"speed","set":false,"tooltip":"units per second","type":"number","value":"80"})")) << declared.c_str();
            EXPECT_TRUE(Has(declared, R"({"name":"door","optional":true,"set":false,"type":"node","value":""})")) << declared.c_str();
            EXPECT_TRUE(Has(declared, R"({"name":"offset","set":false,"type":"vector","value":"0,16,0"})")) << declared.c_str();

            const ControlReply written = Set("A", "values.offset", R"("1,2,3")");

            ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
            EXPECT_EQ(RawOf(written.Result(), "value"), R"("1,2,3")");
            EXPECT_EQ(Get("A", "values.offset.y"), "2.0");
            EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
            EXPECT_EQ(Set("A", "values.offset", R"("up")").ErrorCode(), "type_mismatch");
        }

        TEST_F(ScriptFieldComponentTest, ValuesThatAreNoListOfTextsAreRefusedWithTheFormOfOne) {
            ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="A"/>)"));
            const auto add = [&](StringView values) {
                return Call("scene_add_node", Format(R"({{"name":"B","components":[{{"type":"ScriptComponent","script":"{}","values":{}}}]}})", VirtualPath("patrol.luau"), values));
            };

            const ControlReply object = add(R"({"speed":80})");
            const ControlReply number = add(R"([{"name":"speed","value":80}])");

            EXPECT_EQ(object.ErrorCode(), "bad_snapshot");
            EXPECT_TRUE(Has(object.ErrorMessage(), R"(a list of values, such as [{"name": "speed", "value": "80"}])")) << object.ErrorMessage().c_str();
            EXPECT_EQ(number.ErrorCode(), "bad_snapshot");
            EXPECT_TRUE(Has(number.ErrorMessage(), "every value is written as a text")) << number.ErrorMessage().c_str();
        }

        TEST_F(ScriptFieldComponentTest, AComponentGivenItsScriptAtRunTimeTakesValues) {
            ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="A"/>)"));
            ASSERT_TRUE(Call("scene_add_component", R"({"node":"A","type":"ScriptComponent"})").IsOk());
            EXPECT_EQ(Set("A", "values.speed", "1").ErrorCode(), "not_found");

            ASSERT_TRUE(Set("A", "script", Format(R"("{}")", VirtualPath("patrol.luau"))).IsOk());

            EXPECT_TRUE(Set("A", "values.speed", "1").IsOk());
        }

        TEST_F(ScriptFieldComponentTest, AScenePutAddsChangesAndRemovesEveryValue) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A")));
            const String bare = Snapshot("A");
            const auto withValues = [&](StringView values) {
                const String needle = R"("type":"ScriptComponent")";
                String edited = bare;
                const size_t at = edited.find(needle);
                EXPECT_NE(at, String::npos) << bare.c_str();
                edited.insert(at + needle.size(), Format(R"(,"values":{})", values));
                return edited;
            };

            ASSERT_TRUE(Put("A", withValues(R"([{"name":"speed","type":"number","value":"5"}])")).IsOk());
            EXPECT_EQ(Get("A", "values.speed"), "5.0");
            ASSERT_TRUE(Put("A", withValues(R"([{"name":"speed","value":"6"},{"name":"gone","type":"number","value":"1"}])")).IsOk());
            EXPECT_EQ(Get("A", "values.speed"), "6.0");
            const ControlReply removed = Put("A", bare);

            ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
            EXPECT_EQ(BoolOf(removed.Result(), "changed"), true);
            EXPECT_TRUE(Script("A")._values.GetEntries().empty());
            EXPECT_EQ(Get("A", "values.speed"), "80.0");
            ASSERT_TRUE(Call("undo").IsOk());
            EXPECT_EQ(Get("A", "values.speed"), "6.0");
        }

        TEST_F(ScriptFieldComponentTest, AnUndoTakesAValueBackAndTheHistoryHoldsNoReport) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A")));
            ASSERT_TRUE(Set("A", "values.speed", "7").IsOk());
            const ControlReply history = Call("history");

            ASSERT_TRUE(Call("undo").IsOk());
            EXPECT_TRUE(Script("A")._values.GetEntries().empty());
            EXPECT_EQ(Get("A", "values.speed"), "80.0");
            ASSERT_TRUE(Call("redo").IsOk());
            EXPECT_EQ(Get("A", "values.speed"), "7.0");

            const String steps = RawOf(history.Result(), "steps");
            EXPECT_TRUE(Has(steps, R"("path":"values")")) << steps.c_str();
            EXPECT_FALSE(Has(steps, "declared")) << steps.c_str();
        }

        TEST_F(ScriptFieldComponentTest, ADuplicateHasValuesOfItsOwn) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A", Entry("speed", "number", "5"))));

            const ControlReply copy = Call("scene_duplicate_node", R"({"node":"A","name":"B"})");

            ASSERT_TRUE(copy.IsOk()) << copy.ErrorMessage().c_str();
            EXPECT_EQ(Get("B", "values.speed"), "5.0");
            ASSERT_TRUE(Set("B", "values.speed", "9").IsOk());
            EXPECT_EQ(Get("A", "values.speed"), "5.0");
        }

        TEST_F(ScriptFieldComponentTest, AnInstanceOfANodeFileOverridesItsValues) {
            WriteFile(_content / "config" / "nodes" / "Guard.xml",
                      Format(R"(<node name="Guard" contentVersion="{}"><components>{}</components></node>)", kContentVersion, ScriptXml(Entry("speed", "number", "10"))));
            ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Guard"/><node name="Holder"><children><node ref="nodes/Guard"/></children></node>)"));
            EXPECT_EQ(Get("Guard", "values.speed"), "10.0");

            ASSERT_TRUE(Set("Guard", "values.speed", "20").IsOk());
            ASSERT_NO_FATAL_FAILURE(Reload());

            const String file = SavedFile();
            EXPECT_TRUE(Has(file, R"(ref="nodes/Guard")")) << file.c_str();
            EXPECT_EQ(Get("Guard", "values.speed"), "20.0");
            EXPECT_EQ(Get("Holder/Guard", "values.speed"), "10.0");
        }

        TEST_F(ScriptFieldComponentTest, ANodeFileThatHoldsAnUnusedValueTakesAPutOfAllItsValues) {
            WriteFile(_content / "config" / "nodes" / "Guard.xml",
                      Format(R"(<node name="Guard" contentVersion="{}"><components>{}</components></node>)", kContentVersion, ScriptXml(Entry("gone", "number", "10"))));
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A")));
            NodeFileDocumentSource nodes(_fileSystem, [this] { return &_configs; }, [this] { return _scene; });
            ContentDocuments documents;
            const ContentDocumentsHandle handle = documents.Add(nodes);
            EditorDocuments panels;
            ControlService service;
            RegisterDocumentControl(service, documents, panels, [] { return true; });
            ASSERT_TRUE(CallControlText(service, 1, "doc_open", R"({"path":"config/nodes/Guard.xml"})").IsOk());

            const ControlReply put =
                CallControlText(service, 1, "doc_put", R"({"document":"nodeFile:nodes/Guard","component":"ScriptComponent","path":"values","value":[{"name":"speed","value":"20"}]})");

            ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
            const ControlReply held = CallControlText(service, 1, "doc_get", R"({"document":"nodeFile:nodes/Guard","component":"ScriptComponent","path":"values.speed"})");
            EXPECT_EQ(RawOf(held.Result(), "value"), "20.0");
        }

        TEST_F(ScriptFieldComponentTest, ARenamedOrRetypedFieldKeepsItsStoredValueAndSaysSo) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A", Format("{}{}", Entry("speed", "number", "5"), Entry("greeting", "string", "hi")))));
            EXPECT_FALSE(Has(RawOf(MemberOf(Fields("A").Result(), "fields"), "warning"), "speed"));
            _manager.Reset();
            WriteScript("patrol.luau", R"lua(pace = 80, greeting = 3,)lua");
            ASSERT_NO_FATAL_FAILURE(Load());

            EXPECT_EQ(Get("A", "values.pace"), "80.0");
            EXPECT_EQ(Get("A", "values.greeting"), "3.0");
            const String warning = Get("A", "warning");
            EXPECT_TRUE(Has(warning, "value '5' (number) of field 'speed' is kept and not used: the script declares no such field")) << warning.c_str();
            EXPECT_TRUE(Has(warning, "value 'hi' (string) of field 'greeting' is kept and not used: the field is a number now")) << warning.c_str();

            ASSERT_NO_FATAL_FAILURE(Reload());
            EXPECT_EQ(Script("A")._values.GetEntries().size(), 2u);
            EXPECT_EQ(Get("A", "values.unused[0].value"), R"("5")");

            const ControlReply removed = Call("scene_list_remove", R"({"node":"A","component":"ScriptComponent","path":"values.unused","at":0})");
            ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
            EXPECT_EQ(Script("A")._values.GetEntries().size(), 1u);
        }

        TEST_F(ScriptFieldComponentTest, AValueOfAScriptThatWasNeverReadIsNotBlamedOnItsDeclarations) {
            WriteFile(_dir / "torn.luau", "local S = {");
            ASSERT_NO_FATAL_FAILURE(Start(Format(R"(<node name="Gone"><components>{}</components></node><node name="Torn"><components>{}</components></node>)",
                                                 ScriptXml(Entry("speed", "number", "5"), "gone.luau"), ScriptXml(Entry("speed", "number", "5"), "torn.luau"))));

            for (const StringView node : {StringView("Gone"), StringView("Torn")}) {
                const String warning = Get(node, "warning");
                EXPECT_TRUE(Has(warning, "field 'speed' is kept and not used: the declarations of the script could not be read")) << warning.c_str();
            }

            _manager.Reset();
            WriteScript("torn.luau", "other = 1,");
            ASSERT_NO_FATAL_FAILURE(Load());
            const String mended = Get("Torn", "warning");
            EXPECT_TRUE(Has(mended, "the script declares no such field")) << mended.c_str();
        }

        /// The names of what an inspector draws: hidden fields are not shown to it
        class NameVisitor final : public NullPropertyVisitor {
        public:
            bool BeginCompound(StringView name) override {
                names.emplace_back(name.data(), name.size());
                return true;
            }

            void EndCompound() override {}

            Vector<String> names;

        protected:
            bool VisitValue(StringView name) override {
                names.emplace_back(name.data(), name.size());
                return false;
            }
        };

        TEST_F(ScriptFieldComponentTest, AnInspectorIsOfferedTheDeclaredFieldsAndNoReportOfThem) {
            ASSERT_NO_FATAL_FAILURE(Start(NodeXml("A", Entry("gone", "number", "1"))));
            NameVisitor visitor;

            Script("A").AcceptPropertyVisitor(visitor);

            const auto shows = [&visitor](StringView name) { return eastl::find(visitor.names.begin(), visitor.names.end(), String(name)) != visitor.names.end(); };
            EXPECT_TRUE(shows("speed"));
            EXPECT_TRUE(shows("greeting"));
            EXPECT_TRUE(shows("warning"));
            EXPECT_FALSE(shows("declared"));
        }

        /// content_validate over nodes whose script is a file of a mounted folder
        class ScriptFieldComponentValidateTest : public ContentValidateFixture {
        protected:
            void SetUp() override {
                ContentValidateFixture::SetUp();
                _scripts = TestTempDirectory("BagiEngineScriptFieldValidate");
                MakeEmptyDirectory(_scripts);
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount("sfvalidate"_intern, _scripts));
            }

            void TearDown() override {
                ContentValidateFixture::TearDown();
                CoreManager::GetFileSystem().Unmount("sfvalidate"_intern);
                RemoveDirectory(_scripts);
            }

            Path _scripts;
        };

        TEST_F(ScriptFieldComponentValidateTest, AnUnusedValueAndABadDeclarationAreWarningsAndTheRoundTripHolds) {
            WriteFile(_scripts / "check.luau", FieldScript(R"lua(speed = 1, broken = math.pi,)lua"));
            ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="A"><components><component type="ScriptComponent" script="sfvalidate/check.luau">
  <values><item name="speed" type="number" value="2"/><item name="gone" type="number" value="1"/></values>
</component></components></node>)"));

            const ContentValidateAnswer answer = Validate();

            const Vector<String> expected{String("Warning Component A|ScriptComponent|script"), String("Warning Component A|ScriptComponent|values")};
            EXPECT_EQ(BriefsOf(answer), expected);
            EXPECT_TRUE(MessageOf(answer, "Warning Component A|ScriptComponent|script").find("line 1") != String::npos);
            EXPECT_TRUE(MessageOf(answer, "Warning Component A|ScriptComponent|values").find("'gone'") != String::npos);
        }

        TEST_F(ScriptFieldComponentValidateTest, AValueOfAComponentWithNoScriptIsAWarning) {
            ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="A"><components><component type="ScriptComponent">
  <values><item name="speed" type="number" value="2"/></values>
</component></components></node>)"));

            const ContentValidateAnswer answer = Validate();

            const Vector<String> expected{String("Warning Component A|ScriptComponent|values")};
            EXPECT_EQ(BriefsOf(answer), expected);
        }

        TEST_F(ScriptFieldComponentValidateTest, AFindingOfOneOfSeveralScriptsSaysWhichItIsOf) {
            WriteFile(_scripts / "walk.luau", FieldScript(R"lua(speed = 1,)lua"));
            WriteFile(_scripts / "door.luau", FieldScript(R"lua(door = { type = "node" },)lua"));
            ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="A"><components><component type="ScriptComponent" script="sfvalidate/walk.luau"/>
  <component type="ScriptComponent" script="sfvalidate/door.luau">
  <values><item name="door" type="node" value="nobody"/><item name="gone" type="number" value="1"/></values>
</component></components></node>)"));

            const ContentValidateAnswer answer = Validate();

            const String unused = MessageOf(answer, "Warning Component A|ScriptComponent|values");
            EXPECT_TRUE(StringView(unused).starts_with("ScriptComponent at index 1, 'sfvalidate/door.luau': ")) << unused.c_str();
            const auto link = eastl::find_if(answer.findings.begin(), answer.findings.end(), [](const ContentFinding& finding) { return finding.kind == ContentFindingKind::Reference; });
            ASSERT_NE(link, answer.findings.end());
            EXPECT_TRUE(StringView(link->message).starts_with("ScriptComponent at index 1, 'sfvalidate/door.luau': ")) << link->message.c_str();
        }

    }  // namespace

}  // namespace BECore::Tests
