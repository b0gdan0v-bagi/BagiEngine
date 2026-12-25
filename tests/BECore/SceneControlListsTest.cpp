// The control methods that change the number of elements of a list of a component: `scene_list_insert` and `scene_list_remove`.

#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kListNodes = R"(
<node name="Hud"><components>
  <component type="UICanvasComponent"><elements>
    <element type="UIElement" name="Panel"><components><component type="UITooltipComponent"/></components></element>
  </elements></component>
</components></node>
<node name="Plain"><components><component type="TransformComponent"/></components></node>)";

        class ListEvents : public SubscriptionHolder {
        public:
            ListEvents() {
                Subscribe<SceneEvents::SceneStructureEditedEvent, &ListEvents::OnEdited>(this);
            }

            Vector<const Scene*> scenes;

        private:
            void OnEdited(const SceneEvents::SceneStructureEditedEvent& event) {
                scenes.push_back(event.scene);
            }
        };

        class SceneControlListsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(kListNodes);
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                RegisterSceneControl(_service, [this] { return _active; }, [] { return true; }, &_history);
                RegisterSceneListsControl(_service, [this] { return _active; }, _history, [this] { return _authoring; });
                _client = _service.OpenLocalClient("tool");
            }

            ControlReply Call(StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
                _service.Drain();
                return reply;
            }

            SceneNode& Node(const char* name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            UICanvasComponent& Canvas() {
                return Require(Node("Hud").GetComponent<UICanvasComponent>());
            }

            String Written() const {
                return AuthoredNodesText(_scene->GetRootNode());
            }

            /// The answer of a successful call on the canvas
            void ExpectList(const ControlReply& reply, StringView path, size_t at, size_t size) {
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_EQ(RawOf(reply.View(), "result"),
                          Format(R"({{"at":{},"component":"UICanvasComponent","id":{},"node":"Hud","path":"{}","size":{}}})", at, Node("Hud").GetRuntimeId(), path, size));
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;  // what the provider gives
            bool _authoring = true;
            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _client;
        };

    }  // namespace

    TEST_F(SceneControlListsTest, ANewElementIsFilledBySceneSetAndRemovedAndEachStepIsTakenBack) {
        const String loaded = Written();
        const String name = FreshText("sceneListElement");

        ExpectList(Call("scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","type":"UIElement"})"), "elements", 1, 2);
        ASSERT_EQ(Canvas().GetRoot().children.size(), 2u);
        const String inserted = Written();
        const ControlReply set = Call("scene_set", Format(R"({{"node":"Hud","component":"UICanvasComponent","path":"elements[1].name","value":"{}"}})", name));
        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        const String named = Written();

        ExpectList(Call("scene_list_remove", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","at":1})"), "elements", 1, 1);
        EXPECT_EQ(Written(), loaded);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), named);
        ASSERT_EQ(Canvas().GetRoot().children.size(), 2u);
        EXPECT_EQ(Canvas().GetRoot().children[1]->name.ToStringView(), StringView(name));
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), inserted);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), loaded);
        // The element comes back as the undo took it out
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), inserted);
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), named);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(SceneControlListsTest, AUIComponentIsNamedByItsClassAndAChangeIsAnnouncedAndReportedAsATouchOfTheField) {
        const ListEvents events;
        const uint64_t id = Node("Hud").GetRuntimeId();

        ExpectList(Call("scene_list_insert", Format(R"({{"node":{},"component":"UICanvasComponent","path":"elements[0].components","at":0,"type":"UITextComponent"}})", id)), "elements[0].components",
                   0, 2);
        const UIElement& panel = Require(At(Canvas().GetRoot().children, 0));
        ASSERT_EQ(panel.components.size(), 2u);
        EXPECT_EQ(panel.components[0]->GetTypeMeta().typeName, "UITextComponent");
        ExpectList(Call("scene_list_remove", R"({"node":"Hud","component":"UICanvasComponent","path":"elements[0].components","at":1})"), "elements[0].components", 1, 1);

        EXPECT_EQ(events.scenes, (Vector<const Scene*>{_scene, _scene}));
        ASSERT_EQ(_service.Touches().Size(), 2u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, id);
        EXPECT_EQ(_service.Touches().At(0).component, "UICanvasComponent");
        EXPECT_EQ(_service.Touches().At(0).field, "elements");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

    TEST_F(SceneControlListsTest, AnElementGivenByValueGoesInWithAllItHoldsAsOneStep) {
        const String loaded = Written();
        const String name = FreshText("sceneListValue");
        const String value = Format(R"({{"type":"UIElement","name":"{}","components":[{{"type":"UITooltipComponent"}}],"children":[{{"type":"UIElement","name":"{}-inner"}}]}})", name, name);

        ExpectList(Call("scene_list_insert", Format(R"({{"node":"Hud","component":"UICanvasComponent","path":"elements","value":{}}})", value)), "elements", 1, 2);

        const UIElement& added = Require(At(Canvas().GetRoot().children, 1));
        EXPECT_EQ(added.name.ToStringView(), StringView(name));
        ASSERT_EQ(added.components.size(), 1u);
        EXPECT_EQ(added.components[0]->GetTypeMeta().typeName, "UITooltipComponent");
        EXPECT_EQ(added.children.size(), 1u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Written(), loaded);

        // `type` stands for the one the value leaves out, and a `null` member reads as absent
        ExpectList(Call("scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements[0].components","type":"UITextComponent","value":{},"at":null,"index":null})"),
                   "elements[0].components", 1, 2);
        ExpectList(Call("scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","type":"UIElement","value":null})"), "elements", 1, 2);
    }

    TEST_F(SceneControlListsTest, ARefusedValueOrMemberChangesNothingAndInternsNothing) {
        const String fresh = FreshText("sceneListRefused");
        const String before = Written();
        const auto insert = [this](StringView members) { return Call("scene_list_insert", Format(R"({{"node":"Hud","component":"UICanvasComponent",{}}})", members)); };
        const String named = Format(R"({{"type":"UIElement","name":"{}"}})", fresh);
        const auto refuse = [&](StringView members, StringView code, StringView said) {
            const ControlReply reply = insert(members);
            EXPECT_EQ(reply.ErrorCode(), code) << String(members).c_str();
            EXPECT_NE(reply.ErrorMessage().find(String(said.data(), said.size())), String::npos) << reply.ErrorMessage().c_str();
        };

        refuse(R"("path":"elements","type":"UIElement","vaule":{})", "invalid_params", "'vaule' is not a parameter of scene_list_insert: it takes node, component, index, path, at, type, value");
        refuse(R"("path":"elements","value":7)", "invalid_params", "'value' has to be an object");
        refuse(Format(R"("path":"elements","type":"UITextComponent","value":{})", named), "invalid_params", "value.type");
        refuse(Format(R"("path":"variants","value":{})", named), "invalid_params", "scene_put");
        refuse(R"("path":"elements")", "type_mismatch", R"(list_types(base="UIElement"))");
        refuse(R"("path":"elements[0].components")", "type_mismatch", R"(list_types(base="UIComponent"))");
        refuse(Format(R"("path":"elements","value":{{"name":"{}"}})", fresh), "type_mismatch", R"(list_types(base="UIElement"))");
        refuse(Format(R"("path":"elements","value":{{"type":"UIElement","name":"{}","nmae":1}})", fresh), "bad_snapshot", "value.nmae");
        refuse(Format(R"("path":"elements","value":{{"type":"UIElement","name":"{}","enabled":false}})", fresh), "bad_snapshot", "value.enabled");
        // What only the list refuses is told before the load that would intern the name
        refuse(Format(R"("path":"elements","at":2,"value":{})", named), "out_of_range", "position");
        refuse(Format(R"("path":"elements[5].children","value":{})", named), "not_found", "position");
        refuse(R"("path":"elements[0].components","value":{"type":"UITooltipComponent"})", "component_exists", "already");
        _authoring = false;
        refuse(Format(R"("path":"elements","value":{})", named), "interning", "");

        EXPECT_EQ(Written(), before);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(_service.Touches().Size(), 0u);
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

    TEST_F(SceneControlListsTest, ARefusedCallChangesNothingAndInternsNothing) {
        SceneNode& spawned = Require(_scene->CreateNode("Spawned"_intern, &Node("Plain")));
        spawned.AddComponent(New<UICanvasComponent>());
        const String fresh = FreshText("sceneListType");
        const ListEvents events;
        const String before = Written();

        struct Refusal {
            StringView method;
            String params;
            StringView code;
        };
        const auto canvas = [](StringView members) { return Format(R"({{"node":"Hud","component":"UICanvasComponent",{}}})", members); };
        const Vector<Refusal> refusals{
            {"scene_list_insert", R"({"component":"UICanvasComponent","path":"elements"})", "invalid_params"},
            {"scene_list_insert", R"({"node":"Hud","path":"elements"})", "invalid_params"},
            {"scene_list_insert", canvas(R"("type":"UIElement")"), "invalid_params"},
            {"scene_list_insert", canvas(R"("path":"elements","type":"UIElement","at":"0")"), "invalid_params"},
            {"scene_list_insert", canvas(R"("path":"elements","type":"UIElement","at":-1)"), "invalid_params"},
            {"scene_list_insert", canvas(R"("path":"elements","type":7)"), "invalid_params"},
            {"scene_list_insert", canvas(R"("path":"elements","type":"UIElement","index":-1)"), "invalid_params"},
            {"scene_list_remove", canvas(R"("path":"elements")"), "invalid_params"},
            {"scene_list_remove", canvas(R"("path":"elements","at":0.5)"), "invalid_params"},
            {"scene_list_insert", R"({"node":"Nowhere","component":"UICanvasComponent","path":"elements"})", "node_not_found"},
            {"scene_list_insert", R"({"node":"Plain","component":"UICanvasComponent","path":"elements"})", "component_not_found"},
            {"scene_list_remove", canvas(R"("path":"elements","at":0,"index":1)"), "component_not_found"},
            {"scene_list_insert", R"({"node":"Plain/Spawned","component":"UICanvasComponent","path":"elements","type":"UIElement"})", "generated_node"},
            {"scene_list_insert", canvas(R"("path":"elements[0]")"), "not_a_list"},
            {"scene_list_insert", canvas(R"("path":"modal")"), "not_a_list"},
            {"scene_list_insert", canvas(R"("path":"elements[")"), "invalid_path"},
            {"scene_list_insert", canvas(R"("path":"nothing")"), "not_found"},
            {"scene_list_remove", canvas(R"("path":"elements","at":1)"), "out_of_range"},
            {"scene_list_insert", canvas(R"("path":"elements","type":"UIElement","at":2)"), "out_of_range"},
            {"scene_list_insert", canvas(R"("path":"elements")"), "type_mismatch"},
            {"scene_list_insert", canvas(Format(R"("path":"elements","type":"{}")", fresh)), "unknown_type"},
            {"scene_list_insert", canvas(R"("path":"elements[0].components","type":"UITooltipComponent")"), "component_exists"},
        };
        for (const Refusal& refusal : refusals) {
            EXPECT_EQ(Call(refusal.method, refusal.params).ErrorCode(), refusal.code) << String(refusal.method).c_str() << " " << refusal.params.c_str();
        }
        _active = nullptr;
        EXPECT_EQ(Call("scene_list_insert", canvas(R"("path":"elements","type":"UIElement")")).ErrorCode(), "no_scene");
        EXPECT_EQ(Call("scene_list_remove", canvas(R"("path":"elements","at":0)")).ErrorCode(), "no_scene");

        EXPECT_EQ(Written(), before);
        EXPECT_TRUE(Require(spawned.GetComponent<UICanvasComponent>())._elements.empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_service.Touches().Size(), 0u);
        EXPECT_TRUE(events.scenes.empty());
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

}  // namespace BECore::Tests
