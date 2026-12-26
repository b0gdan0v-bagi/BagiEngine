// `scene_set` of a field that names a node or a component: a node path, a node id or a reference text, the ids it gives and its refusals

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/SceneReferencesTest.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kReferenceScript = R"lua(return { fields = { door = { type = "node" }, spots = { type = "nodes" } } })lua";

        class SceneControlReferenceTest : public ScriptSceneTest {
        protected:
            SceneControlReferenceTest() : ScriptSceneTest("sctrlrefs") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                WriteFile(_dir / "refs.luau", kReferenceScript);
                ASSERT_NO_FATAL_FAILURE(Load(Format(
                    R"(<node name="Button"><components><component type="ScriptComponent" script="{}"><values><item name="gone" type="node" value="away"/></values></component></components></node>
                       <node name="Level"><children><node name="Door"/><node name="Spot"/></children></node>)",
                    VirtualPath("refs.luau"))));
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                Node("Button").AddComponent(New<SrLinkComponent>());

                RegisterSceneControl(_service, [this] { return _scene; }, [this] { return _authoring; }, &_history);
                RegisterSceneListsControl(_service, [this] { return _scene; }, _history, [this] { return _authoring; });
                RegisterSceneStructureControl(_service, [this] { return _scene; }, [this] { return _authoring; }, _history);
                _client = _service.OpenLocalClient("tool");
                _history.Bind(*_scene);
            }

            ControlReply Call(StringView method, StringView params) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
                _service.Drain();
                return reply;
            }

            /// `scene_set` of a field of a component of `Button`; @p value is JSON
            ControlReply Set(StringView path, StringView value, StringView component = "ScriptComponent") {
                return Call("scene_set", Format(R"({{"node":"Button","component":"{}","path":"{}","value":{}}})", component, path, value));
            }

            /// The text the reference at @p path of `Button` holds
            String Held(StringView path) {
                IComponent& component = path.starts_with("values.") ? static_cast<IComponent&>(Script("Button")) : static_cast<IComponent&>(Require(Node("Button").GetComponent<SrLinkComponent>()));
                const auto read = GetProperty(TypedRef::Of(component), path);
                EXPECT_TRUE(read.has_value()) << (read.has_value() ? "" : read.error().message.c_str());
                const String* const text = read.has_value() ? std::get_if<String>(&*read) : nullptr;
                return text != nullptr ? *text : String("no text");
            }

            SceneNode* Target(StringView path) {
                const String text = Held(path);
                return FindReferencedNode(Node("Button"), StringView(text));
            }

            size_t StepCount() const {
                return _history.GetSteps().GetStepCount();
            }

            ControlService _service;
            IntrusivePtr<ControlClient> _client;
            SceneEditHistory _history;
            Scene* _scene = nullptr;
            bool _authoring = true;
        };

    }  // namespace

    TEST_F(SceneControlReferenceTest, ANodePathGivesTheIdAndTheFieldAsOneStepThatUndoTakesBack) {
        SceneNode& door = Node("Door");

        const ControlReply reply = Set("values.door", R"("Level/Door")");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const PoolString id = door.GetRefId();
        ASSERT_FALSE(id.Empty());
        EXPECT_EQ(Held("values.door"), String(id.ToStringView().data(), id.ToStringView().size()));
        EXPECT_EQ(RawOf(reply.Result(), "value"), Format(R"("{}")", id.ToStringView()));
        EXPECT_EQ(StepCount(), 1u);

        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Held("values.door"), "");
        EXPECT_TRUE(door.GetRefId().Empty());
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(door.GetRefId(), id);
        EXPECT_EQ(Target("values.door"), &door);
    }

    TEST_F(SceneControlReferenceTest, ANodeIdAndAReferenceTextNameTheSameNodeAndAnEmptyTextClears) {
        SceneNode& door = Node("Door");
        SceneNode& spot = Node("Spot");
        spot.SetRefId("spot"_intern);

        ASSERT_TRUE(Set("values.door", Format("{}", door.GetRuntimeId())).IsOk());
        EXPECT_EQ(Target("values.door"), &door);

        // A reference text stays as written, also one that only a Play would not have in the pool
        _authoring = false;
        ASSERT_TRUE(Set("values.door", R"("spot")").IsOk());
        EXPECT_EQ(Held("values.door"), "spot");

        const size_t steps = StepCount();
        ASSERT_TRUE(Set("values.door", R"("spot")").IsOk());
        EXPECT_EQ(StepCount(), steps) << "the value held already is no step";

        ASSERT_TRUE(Set("values.door", R"("")").IsOk());
        EXPECT_EQ(Held("values.door"), "");
        EXPECT_EQ(StepCount(), steps + 1);
    }

    TEST_F(SceneControlReferenceTest, ARenamedTargetIsStillNamed) {
        SceneNode& door = Node("Door");
        ASSERT_TRUE(Set("values.door", R"("Level/Door")").IsOk());

        ASSERT_TRUE(Call("scene_rename_node", R"({"node":"Level/Door","name":"Gate"})").IsOk());

        EXPECT_EQ(Target("values.door"), &door);
    }

    TEST_F(SceneControlReferenceTest, TheElementsOfANodeListAreSetAndRemoved) {
        ASSERT_TRUE(Call("scene_list_insert", R"({"node":"Button","component":"ScriptComponent","path":"values.spots"})").IsOk());
        ASSERT_TRUE(Call("scene_list_insert", R"({"node":"Button","component":"ScriptComponent","path":"values.spots"})").IsOk());

        ASSERT_TRUE(Set("values.spots[0]", R"("Level/Door")").IsOk());
        ASSERT_TRUE(Set("values.spots[1]", Format("{}", Node("Spot").GetRuntimeId())).IsOk());
        EXPECT_EQ(Target("values.spots[0]"), &Node("Door"));
        EXPECT_EQ(Target("values.spots[1]"), &Node("Spot"));

        ASSERT_TRUE(Call("scene_list_remove", R"({"node":"Button","component":"ScriptComponent","path":"values.spots","at":0})").IsOk());
        EXPECT_EQ(Target("values.spots[0]"), &Node("Spot"));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Target("values.spots[0]"), &Node("Door"));
    }

    TEST_F(SceneControlReferenceTest, TheReferenceFieldsOfAComponentTakeAPathToo) {
        Node("Door").AddComponent(New<SrLinkComponent>());

        ASSERT_TRUE(Set("target", R"("Level/Spot")", "SrLinkComponent").IsOk());
        ASSERT_TRUE(Set("link", R"("Level/Door")", "SrLinkComponent").IsOk());

        EXPECT_EQ(Target("target"), &Node("Spot"));
        EXPECT_EQ(Target("link"), &Node("Door"));
        const ControlReply bare = Set("link", R"("Level/Spot")", "SrLinkComponent");
        EXPECT_EQ(bare.ErrorCode(), "not_found") << "the node has no component of the class";
        EXPECT_EQ(Target("link"), &Node("Door"));
    }

    TEST_F(SceneControlReferenceTest, ARefusedTargetWritesNothingAndGivesNoId) {
        SceneNode& door = Node("Door");
        SceneNode& spot = Node("Spot");
        spot.SetEditorFlags(EditorFlags::Locked);
        SceneNode& made = Require(_scene->CreateNode("Made"_intern).Get());
        made.SetGenerated(true);

        struct Refusal {
            String value;
            StringView code;
            StringView named;
        };
        const Refusal refusals[] = {
            {R"("Level/Dor")", "not_found", "Level/Dor"},
            {R"("Level/[")", "not_found", "Level/["},
            {"999999999", "not_found", "999999999"},
            {"0", "not_found", "0"},
            {"-1", "not_found", "-1"},
            {Format("{}", _scene->GetRootNode().GetRuntimeId()), "not_found", "root"},
            {"1.5", "type_mismatch", "node path"},
            {"true", "type_mismatch", "node path"},
            {R"("Level/Spot")", "read_only", "locked"},
            {R"("Made")", "generated_node", "Made"},
        };
        for (const Refusal& refusal : refusals) {
            const ControlReply reply = Set("values.door", StringView(refusal.value));
            EXPECT_EQ(reply.ErrorCode(), refusal.code) << refusal.value.c_str();
            EXPECT_TRUE(Has(reply.ErrorMessage(), refusal.named)) << reply.ErrorMessage().c_str();
        }

        EXPECT_EQ(Held("values.door"), "");
        EXPECT_TRUE(door.GetRefId().Empty());
        EXPECT_TRUE(spot.GetRefId().Empty());
        EXPECT_TRUE(made.GetRefId().Empty());
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneControlReferenceTest, AFieldThatCannotBeWrittenGivesNoId) {
        // An entry of a field the script does not declare is shown read-only, and its link is a reference all the same
        const ControlReply reply = Set("values.unused[0].value", R"("Level/Door")");

        EXPECT_EQ(reply.ErrorCode(), "read_only") << reply.ErrorMessage().c_str();
        EXPECT_TRUE(Node("Door").GetRefId().Empty());
    }

    TEST_F(SceneControlReferenceTest, AGeneratedOwnerNamesANodeWithNoStep) {
        Node("Button").SetGenerated(true);
        SceneNode& door = Node("Door");

        ASSERT_TRUE(Set("values.door", R"("Level/Door")").IsOk());

        EXPECT_EQ(Target("values.door"), &door);
        EXPECT_EQ(StepCount(), 0u);
    }

}  // namespace BECore::Tests
