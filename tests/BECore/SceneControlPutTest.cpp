// The control method `scene_put` for values: a snapshot edited as text goes back into the scene, over a ConfigManager of its own on a temporary folder.

#include "SceneControlPutTest.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/SceneEditorSaveTypes.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlPutTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Box"><components>
    <component type="TransformComponent" x="10" y="20" width="30" height="40" />
    <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4" /></component>
    <component type="SpriteRendererComponent" spriteId="PutTestSprite" />
    <component type="PutProbeComponent" level="500" />
  </components></node>
  <node name="Hud"><components>
    <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
      <elements>
        <element type="UIElement" name="Title" x="8" y="8" width="184" height="30" color="@primary" cornerRadius="6">
          <components><component type="UITextComponent" text="Title" textColor="@accent" /></components>
          <children><element type="UIElement" name="Mark" width="4" height="4" /></children>
        </element>
      </elements>
    </component>
  </components></node>
  <node name="Group"><children>
    <node name="Cell" layer="1" />
    <node name="Other" />
  </children></node>
</nodes></scene></scenes></SceneManager>
)";

        constexpr StringView kIdMember = R"("id":)";

        class StructureEvents : public SubscriptionHolder {
        public:
            StructureEvents() {
                Subscribe<SceneEvents::SceneStructureEditedEvent, &StructureEvents::OnStructure>(this);
                Subscribe<SceneEvents::SceneNodeEditedEvent, &StructureEvents::OnNode>(this);
            }

            size_t structure = 0;
            size_t node = 0;

        private:
            void OnStructure(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
                ++structure;
            }
            void OnNode(const SceneEvents::SceneNodeEditedEvent& /*event*/) {
                ++node;
            }
        };

        /// @p text with the first @p from made @p to, which has to be there
        String With(StringView text, StringView from, StringView to) {
            String edited(text.data(), text.size());
            const size_t at = edited.find(String(from.data(), from.size()));
            EXPECT_NE(at, String::npos) << "no '" << String(from).c_str() << "' in " << edited.c_str();
            if (at != String::npos) {
                edited.replace(at, from.size(), to.data(), to.size());
            }
            return edited;
        }

        /// @p snapshot with every `id` member of a node entry taken out
        String WithoutIds(StringView snapshot) {
            String out;
            size_t at = 0;
            for (size_t found = snapshot.find(kIdMember); found != StringView::npos; found = snapshot.find(kIdMember, at)) {
                out.append(snapshot.data() + at, found - at);
                at = snapshot.find(',', found) + 1;
            }
            out.append(snapshot.data() + at, snapshot.size() - at);
            return out;
        }

        class SceneControlPutTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineSceneControlPutTest");
                RemoveDirectory(_folder);
                WriteFile(_folder / "root" / "config" / "SceneConfig.xml", kSceneConfig);
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                _configs.Initialize();
                _manager = Load();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                RegisterSceneControl(_service, [this] { return _active; });
                RegisterSceneSaveControl(_service, [this] { return _active; }, [this] { return &_configs; });
                RegisterSceneSnapshotControl(_service, [this] { return _active; });
                RegisterScenePutControl(_service, [this] { return _active; }, [this] { return _authoring; }, _history);
                _client = _service.OpenLocalClient("tool");
            }

            void TearDown() override {
                _history.Clear();
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            IntrusivePtr<SceneManager> Load() {
                const NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
                IntrusivePtr<SceneManager> manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), loader);
                manager->Initialize();
                return manager;
            }

            ControlReply Call(StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
                _service.Drain();
                return reply;
            }

            /// The `snapshot` of the node at @p path, of the scene when it is empty
            String Snapshot(StringView path = {}) {
                const ControlReply reply = Call("scene_snapshot", path.empty() ? String("{}") : Format(R"({{"node":"{}"}})", path));
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "snapshot");
            }

            ControlReply Put(StringView path, StringView snapshot) {
                const String node = path.empty() ? String("null") : Format(R"("{}")", path);
                return Call("scene_put", Format(R"({{"node":{},"snapshot":{}}})", node, snapshot));
            }

            /// A put that succeeds, with whether it says it changed something
            bool PutChanges(StringView path, StringView snapshot) {
                const ControlReply reply = Put(path, snapshot);
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_EQ(RawOf(reply.Result(), "added"), "[]");
                return BoolOf(reply.Result(), "changed").value_or(false);
            }

            SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            PutProbeComponent& Probe() {
                return Require(Node("Box").GetComponent<PutProbeComponent>());
            }

            UICanvasComponent& Canvas() {
                return Require(Node("Hud").GetComponent<UICanvasComponent>());
            }

            UIElement& Element(PoolString name) {
                return Require(Canvas().GetRoot().FindByName(name));
            }

            /// The put fails with @p code, its message names @p place, and nothing shows that it was tried
            void ExpectRefused(StringView path, StringView snapshot, StringView code, StringView place) {
                const String authored = AuthoredNodesText(_scene->GetRootNode());
                const size_t steps = _history.GetSteps().GetStepCount();
                const size_t touches = _service.Touches().Size();
                const StructureEvents events;

                const ControlReply reply = Put(path, snapshot);

                EXPECT_EQ(reply.ErrorCode(), code) << reply.ErrorMessage().c_str() << "\n" << String(snapshot).c_str();
                EXPECT_NE(reply.ErrorMessage().find(String(place.data(), place.size())), String::npos) << reply.ErrorMessage().c_str();
                EXPECT_EQ(AuthoredNodesText(_scene->GetRootNode()), authored);
                EXPECT_EQ(_history.GetSteps().GetStepCount(), steps);
                EXPECT_EQ(_service.Touches().Size(), touches);
                EXPECT_EQ(events.structure + events.node, 0u);
            }

            ControlService _service;
            Path _folder;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;  // what the providers give
            bool _authoring = true;
            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _client;
        };

        /// The snapshot of the scene with a value of every kind changed
        String EditedValues(StringView snapshot, StringView freshName) {
            String edited = With(snapshot, R"("name":"Box")", Format(R"("name":"{}")", freshName));
            edited = With(edited, R"("name":"Cell")", R"("name":"Cell2")");
            edited = With(edited, R"("layer":1)", R"("layer":-7)");
            edited = With(edited, R"("x":10.0,)", R"("x":11.5,)");
            edited = With(edited, R"("flipX":false)", R"("flipX":true)");
            edited = With(edited, R"("label":"probe")", Format(R"("label":"{} label")", freshName));
            edited = With(edited, R"("open":1)", R"("open":9)");
            edited = With(edited, R"("tag":"")", Format(R"("tag":"{}_tag")", freshName));
            edited = With(edited, R"("values":[3,4])", R"("values":[5,6,7])");
            edited = With(edited, R"("cornerRadius":"6",)", "");
            edited = With(edited, R"("color":"@primary")", R"("color":"@accent")");
            edited = With(edited, R"("text":"Title")", R"("text":"Header")");
            edited = With(edited, R"("name":"Title")", Format(R"("name":"{}_element")", freshName));
            edited = With(edited, R"("width":"4")", R"("width":"12")");
            return edited;
        }

    }  // namespace

    TEST_F(SceneControlPutTest, ASnapshotPutBackChangesNothing) {
        const StructureEvents events;
        const uint64_t version = _history.Version();

        for (const StringView path : {"", "Box", "Hud", "Group"}) {
            EXPECT_FALSE(PutChanges(path, Snapshot(path))) << String(path).c_str();
        }
        // What a node entry leaves out stays, and the id of the entry itself says nothing
        EXPECT_FALSE(PutChanges("Group", "{}"));
        EXPECT_FALSE(PutChanges("Group", R"({"id":999999,"name":"Group","layer":0})"));
        EXPECT_FALSE(PutChanges("", "{}"));

        EXPECT_EQ(_history.Version(), version);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(_service.Touches().Size(), 0u);
        EXPECT_EQ(events.structure + events.node, 0u);
    }

    TEST_F(SceneControlPutTest, ValuesOfEveryKindAreWrittenInPlaceAsOneStep) {
        const String start = Snapshot();
        const String name = FreshText("putValues");
        const String edited = EditedValues(start, name);
        UIElement& title = Element("Title"_intern);
        UIElement& mark = Element("Mark"_intern);
        UIComponent* const text = title.components.front().Get();
        IComponent* const transform = Node("Box").GetComponents().front().Get();
        const StructureEvents events;

        ASSERT_TRUE(PutChanges("", edited));

        const String end = Snapshot();
        EXPECT_EQ(end, edited);
        EXPECT_EQ(&Element(PoolString::Intern(Format("{}_element", StringView(name)))), &title);
        EXPECT_EQ(&Element("Mark"_intern), &mark);
        EXPECT_EQ(title.components.front().Get(), text);
        EXPECT_EQ(Node(name).GetComponents().front().Get(), transform);
        EXPECT_EQ(title.box, UIBoxStyle{});
        EXPECT_EQ(events.structure, 1u);
        EXPECT_EQ(events.node, 0u);
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_TRUE(_history.IsDirty());

        for (int32_t round = 0; round < 2; ++round) {
            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(Snapshot(), start);
            ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
            EXPECT_EQ(Snapshot(), end);
        }
    }

    TEST_F(SceneControlPutTest, EnabledGoesThroughItsSetterAndTheComponentHearsOfEachWrittenField) {
        PutProbeComponent& probe = Probe();
        String edited = With(Snapshot("Box"), R"("label":"probe")", R"("label":"other")");
        edited = With(edited, R"("enabled":true,"label")", R"("enabled":false,"label")");

        ASSERT_TRUE(PutChanges("Box", edited));

        EXPECT_FALSE(probe.IsEnabled());
        EXPECT_EQ(probe.enabledChanges, 1);
        // The flag is written last, after what it may be asked to start with
        ASSERT_EQ(probe.written.size(), 2u);
        EXPECT_EQ(probe.written[0], "label");
        EXPECT_EQ(probe.written[1], "enabled");
        const ControlTouches& touches = _service.Touches();
        ASSERT_EQ(touches.Size(), 2u);
        for (size_t i = 0; i < touches.Size(); ++i) {
            EXPECT_EQ(touches.At(i).nodeId, Node("Box").GetRuntimeId());
            EXPECT_EQ(touches.At(i).component, "PutProbeComponent");
            EXPECT_EQ(touches.At(i).client.Get(), _client.Get());
        }
        EXPECT_EQ(touches.At(0).field, "enabled");
        EXPECT_EQ(touches.At(1).field, "label");
    }

    TEST_F(SceneControlPutTest, ANodeAndACanvasAreTouchedOnceAndTheAnswerNamesTheNodeAsItIsAfterwards) {
        String edited = With(Snapshot("Hud"), R"("name":"Hud")", R"("name":"Group")");
        edited = With(edited, R"("width":"4")", R"("width":"12")");
        edited = With(edited, R"("text":"Title")", R"("text":"Group")");
        const uint64_t id = Node("Hud").GetRuntimeId();

        const ControlReply reply = Put("Hud", edited);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(reply.Result(), "id"), static_cast<int64_t>(id));
        EXPECT_EQ(StringOf(reply.Result(), "node"), "Group");
        EXPECT_EQ(StringOf(reply.Result(), "scene"), "Main");
        const ControlTouches& touches = _service.Touches();
        ASSERT_EQ(touches.Size(), 2u);
        EXPECT_TRUE(touches.At(0).component.empty());
        EXPECT_EQ(touches.At(1).component, "UICanvasComponent");
        EXPECT_EQ(touches.At(1).field, "elements");
    }

    TEST_F(SceneControlPutTest, AFieldALoadLeftOutOfRangeStaysUntilTheClientWritesIt) {
        ASSERT_EQ(Probe().level, 500);

        ASSERT_TRUE(PutChanges("Box", With(Snapshot("Box"), R"("label":"probe")", R"("label":"other")")));

        EXPECT_EQ(Probe().level, 500);
        EXPECT_EQ(Probe().label, "other");
        ExpectRefused("Box", With(Snapshot("Box"), R"("level":500)", R"("level":501)"), "bad_snapshot", "components[3].level");
        ASSERT_TRUE(PutChanges("Box", With(Snapshot("Box"), R"("level":500)", R"("level":50)")));
        EXPECT_EQ(Probe().level, 50);
    }

    TEST_F(SceneControlPutTest, AValueNoReaderTakesStaysUntilTheClientReplacesItEvenWithTheDefault) {
        TransformComponent& transform = Require(Node("Box").GetComponent<TransformComponent>());
        // Saved as null
        transform._x = std::numeric_limits<float>::quiet_NaN();

        EXPECT_FALSE(PutChanges("Box", Snapshot("Box")));
        ASSERT_TRUE(PutChanges("Box", With(Snapshot("Box"), R"("y":20.0)", R"("y":21.0)")));
        EXPECT_TRUE(std::isnan(transform._x));

        ASSERT_TRUE(PutChanges("Box", With(Snapshot("Box"), R"("x":null)", R"("x":0.0)")));
        EXPECT_EQ(transform._x, 0.0f);
    }

    TEST_F(SceneControlPutTest, AFieldTheLiveEntryLeavesOutComesFromTheGivenEntry) {
        SpriteRendererComponent& sprite = Require(Node("Box").GetComponent<SpriteRendererComponent>());
        // With a sprite id the path is made from it and not saved
        sprite._texturePath = "textures/made-from-the-id.png"_intern;
        const String start = Snapshot("Box");

        ASSERT_TRUE(PutChanges("Box", With(start, R"("spriteId":"PutTestSprite",)", R"("spriteId":"","texturePath":"",)")));

        EXPECT_TRUE(sprite._spriteId.Empty());
        EXPECT_TRUE(sprite._texturePath.Empty());
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(sprite._texturePath, "textures/made-from-the-id.png"_intern);
        EXPECT_EQ(Snapshot("Box"), start);
    }

    TEST_F(SceneControlPutTest, ARefusedPutChangesNothingAndInternsNothing) {
        SceneNode& spawned = Require(_scene->CreateNode("Spawned"_intern, &Node("Group")));
        const String box = Snapshot("Box");
        const String hud = Snapshot("Hud");
        const String group = Snapshot("Group");
        const String fresh = FreshText("putRefused");
        // Each starts with writes that would pass, and new names
        const String renamed = With(box, R"("name":"Box")", Format(R"("name":"{}")", fresh));
        const String tagged = With(renamed, R"("tag":"")", Format(R"("tag":"{}_tag")", fresh));
        const String retitled = With(hud, R"("name":"Title")", Format(R"("name":"{}_element")", fresh));

        ExpectRefused("Box", With(tagged, R"("values":[3,4])", R"("values":[3,"4"])"), "bad_snapshot", "components[3].values");
        ExpectRefused("Box", With(tagged, R"("level":500)", R"("level":-1)"), "bad_snapshot", "components[3].level");
        ExpectRefused("Box", With(tagged, R"("level":500)", R"("level":500,"levle":1)"), "bad_snapshot", "levle");
        ExpectRefused("Box", With(tagged, R"("label":"probe")", R"("label":"a\u0000b")"), "bad_snapshot", "components[3].label");
        ExpectRefused("Box", With(tagged, R"("enabled":true,"label")", R"("enabled":1,"label")"), "bad_snapshot", "components[3].enabled");
        ExpectRefused("Box", With(tagged, R"("serial":1)", R"("serial":2)"), "read_only", "components[3].serial");
        ExpectRefused("Box", With(tagged, R"("locked":2)", R"("locked":3)"), "read_only", "components[3].part");
        ExpectRefused("Box", With(tagged, R"("secret":1)", R"("secret":2)"), "hidden", "components[3].secret");
        ExpectRefused("Box", With(tagged, R"("sealed":3)", R"("sealed":4)"), "hidden", "components[3].part");
        ExpectRefused("Box", With(tagged, R"("type":"PutProbeComponent")", R"("type":"NoSuchComponent")"), "unknown_type", "components[3]");
        ExpectRefused("Box", With(tagged, R"("type":"PutProbeComponent")", R"("type":"QuadRendererComponent")"), "bad_snapshot", "components");
        ExpectRefused("Box", With(renamed, R"("layer":0)", R"("layer":4294967296)"), "bad_snapshot", "layer");
        ExpectRefused("Box", With(renamed, R"("layer":0)", R"("layer":0,"extra":1)"), "bad_snapshot", "extra");
        ExpectRefused("Box", With(renamed, R"("layer":0)", R"("layer":0,"layer":1)"), "bad_snapshot", "layer");
        ExpectRefused("Box", With(renamed, R"("layer":0)", R"("layer":0,"type":"Node2")"), "read_only", "type");
        ExpectRefused("Box", With(renamed, R"("layer":0)", R"("layer":0,"sourceRef":"nodes/Other")"), "read_only", "sourceRef");
        ExpectRefused("Box", With(box, R"("name":"Box")", R"("name":"  ")"), "bad_snapshot", "name");

        ExpectRefused("Hud", With(retitled, R"("width":"4")", R"("width":"wide")"), "bad_snapshot", "components[0].elements");
        ExpectRefused("Hud", With(retitled, R"("name":"Mark")", R"("name":"Mark","nmae":1)"), "bad_snapshot", "nmae");
        ExpectRefused("Hud", With(retitled, R"("type":"UITextComponent")", R"("type":"UIInputClicker")"), "bad_snapshot", "components[0]");

        const String cell = Format(R"("id":{})", Node("Cell").GetRuntimeId());
        const String other = Format(R"("id":{})", Node("Other").GetRuntimeId());
        const String moved = With(group, R"("name":"Cell")", Format(R"("name":"{}")", fresh));
        ExpectRefused("Group", With(moved, other, cell), "bad_snapshot", "children[1].id");
        ExpectRefused("Group", With(moved, other, R"("id":999999999)"), "node_not_found", "children[1]");
        ExpectRefused("Group", With(moved, other, Format(R"("id":{})", spawned.GetRuntimeId())), "node_not_found", "children[1]");
        ExpectRefused("Group", With(moved, other, Format(R"("id":{})", Node("Box").GetRuntimeId())), "node_not_found", "children[1]");
        ExpectRefused("Group", With(moved, other, R"("id":"2")"), "bad_snapshot", "children[1].id");
        ExpectRefused("Group", With(moved, other + ",", ""), "bad_snapshot", "children[1]");
        ExpectRefused("Group", Format(R"({{"children":[{{{}}}]}})", cell), "bad_snapshot", "children");
        ExpectRefused("Group", Format(R"({{"children":[{{{}}},{{{}}}]}})", other, cell), "bad_snapshot", "children[0]");
        ExpectRefused("Group", R"({"children":{}})", "bad_snapshot", "children");
        ExpectRefused("Group", R"({"components":[{"enabled":true}]})", "bad_snapshot", "components[0]");
        ExpectRefused("", R"({"name":"Root"})", "bad_snapshot", "name");

        ExpectRefused("Nowhere", "{}", "node_not_found", "Nowhere");
        ExpectRefused("Group/Spawned", "{}", "generated_node", "Spawned");
        ExpectRefused("Box", "[]", "invalid_params", "snapshot");
        EXPECT_EQ(Call("scene_put", R"({"snapshot":{}})").ErrorCode(), "invalid_params");
        _active = nullptr;
        EXPECT_EQ(Put("Box", "{}").ErrorCode(), "no_scene");

        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
        EXPECT_FALSE(PoolString::Find(StringView(Format("{}_tag", StringView(fresh)))).has_value());
        EXPECT_FALSE(PoolString::Find(StringView(Format("{}_element", StringView(fresh)))).has_value());
    }

    TEST_F(SceneControlPutTest, OutsideTheAuthoringModeOnlyNamesTheProgramKnowsAreWritten) {
        _authoring = false;
        const String fresh = FreshText("putUnknown");
        const String box = Snapshot("Box");
        const String hud = Snapshot("Hud");

        ExpectRefused("Box", With(box, R"("name":"Box")", Format(R"("name":"{}")", fresh)), "interning", "node takes only a name");
        ExpectRefused("Box", With(box, R"("tag":"")", Format(R"("tag":"{}")", fresh)), "interning", "components[3].tag");
        ExpectRefused("Hud", With(hud, R"("name":"Mark")", Format(R"("name":"{}")", fresh)), "interning", "components[0].elements");
        ExpectRefused("Hud", With(hud, R"("color":"@primary")", Format(R"("color":"@{}")", fresh)), "interning", "components[0].elements");
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        String edited = With(box, R"("name":"Box")", R"("name":"Other")");
        edited = With(edited, R"("tag":"")", R"("tag":"Cell")");
        edited = With(edited, R"("label":"probe")", Format(R"("label":"{}")", fresh));
        const PutProbeComponent& probe = Probe();
        ASSERT_TRUE(PutChanges("Box", edited));
        EXPECT_EQ(probe.tag, "Cell"_intern);
        EXPECT_EQ(probe.label, fresh);
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

    TEST_F(SceneControlPutTest, ARefusedPutKeepsTheStepThatCanBeRedone) {
        ASSERT_TRUE(PutChanges("Box", With(Snapshot("Box"), R"("label":"probe")", R"("label":"other")")));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);

        ExpectRefused("Box", With(Snapshot("Box"), R"("serial":1)", R"("serial":2)"), "read_only", "components[3].serial");
        EXPECT_FALSE(PutChanges("Box", Snapshot("Box")));

        EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Probe().label, "other");
    }

    TEST_F(SceneControlPutTest, WhatAPutWroteSurvivesASaveAndAReload) {
        // A save writes the values of the scene as they are, and this one a reader refuses
        Probe().level = 7;
        ASSERT_TRUE(PutChanges("", EditedValues(Snapshot(), FreshText("putSaved"))));
        const String put = Snapshot();

        const ControlReply saved = Call("scene_save", "{}");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const IntrusivePtr<SceneManager> reloaded = Load();
        _active = reloaded->GetSceneByName("Main"_intern);

        EXPECT_EQ(WithoutIds(Snapshot()), WithoutIds(put));
        _active = _scene;
    }

}  // namespace BECore::Tests
