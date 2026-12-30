// The inspector's rows of a node and a component reference, of a script's fields too: a pick goes through the ReferenceHost into one history step, and only
// nodes that can be named are offered.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/SceneReferencesTest.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/ScriptComponent.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kWindowSize{800.0f, 880.0f};

    }  // namespace

    class ReferenceInspectorTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            StartImGui();

            _scene = New<Scene>();
            _scene->Initialize();
            _owner = &Make("Owner");
            _owner->AddComponent(New<SrLinkComponent>());
            _history.Bind(*_scene);
        }

        void TearDown() override {
            StopImGui();
        }

        SceneNode& Make(StringView name) {
            const IntrusivePtr<SceneNode> node = _scene->CreateNode(PoolString::Intern(name));
            node->SetGenerated(false);
            return *node;
        }

        SrLinkComponent& Link() {
            return Require(_owner->GetComponent<SrLinkComponent>());
        }

        void OnDraw() override {
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            ImGui::Begin("Inspector");
            const auto makeText = [this](SceneNode& target) { return _history.MakeReference(*_scene, _capture, *_owner, target); };
            const ReferenceHost references{*_owner, makeText};
            IComponent* const components[] = {_shown != nullptr ? _shown : &Link()};
            _history.BeginEdit(*_scene, _capture, components);
            if (RenderComponentInspector(components[0], nullptr, nullptr, nullptr, &references)) {
                _history.CommitEdit(*_scene, _capture, "Edit");
            }
            ImGui::End();
        }

        /// The item submitted before the one `Find()` answers for @p part: a combo records no label of its own
        const ImGuiItemRecord* Before(StringView part) const {
            const ImGuiItemRecord* const item = Find(part);
            return item != nullptr && item != _index.Items().data() ? item - 1 : nullptr;
        }

        IntrusivePtr<Scene> _scene;
        SceneNode* _owner = nullptr;
        /// The component the inspector shows instead of the probe, when a case sets one
        IComponent* _shown = nullptr;
        SceneEditHistory _history;
        SceneEditCapture _capture;
    };

    TEST_F(ReferenceInspectorTest, APickAndAClearAreEachOneStep) {
        SceneNode& goal = Make("Goal");
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("target_pick"));
        ASSERT_NO_FATAL_FAILURE(Click("Goal##picker_node"));
        EXPECT_EQ(Link().target.Get(*_owner), &goal);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        ASSERT_NO_FATAL_FAILURE(Click("clear_reference"));
        EXPECT_TRUE(Link().target.IsEmpty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

    TEST_F(ReferenceInspectorTest, AComponentReferenceOffersOnlyTheNodesThatHaveTheComponent) {
        Make("Bare");
        SceneNode& linked = Make("Linked");
        linked.AddComponent(New<SrLinkComponent>());
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("link_pick"));
        EXPECT_FALSE(Shows("Bare##picker_node"));
        ASSERT_NO_FATAL_FAILURE(Click("Linked##picker_node"));
        EXPECT_EQ(Link().link.Get(*_owner), linked.GetComponent<SrLinkComponent>().Get());
    }

    TEST_F(ReferenceInspectorTest, AGeneratedNodeIsNotOffered) {
        Make("Made").SetGenerated(true);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("target_pick"));
        ASSERT_TRUE(Shows("Owner##picker_node"));
        EXPECT_FALSE(Shows("Made##picker_node"));
    }

    TEST_F(ReferenceInspectorTest, ALinkFieldOfAScriptDrawsThePickerAndAChoiceACombo) {
        SceneNode& goal = Make("Goal");
        const auto script = New<ScriptComponent>();
        _owner->AddComponent(script);
        ScriptFieldDecl door;
        door.name = "door";
        door.type = ScriptFieldType::Node;
        door.defaultValue = String();
        ScriptFieldDecl mode;
        mode.name = "mode";
        mode.type = ScriptFieldType::Choice;
        mode.defaultValue = String("walk");
        mode.options = {"walk", "fly"};
        const auto schema = New<ScriptFieldSchema>();
        schema->Assign({door, mode});
        script->_values.SetSchema(schema);
        _shown = script.Get();
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("values"));

        ASSERT_NO_FATAL_FAILURE(Click("door_pick"));
        ASSERT_NO_FATAL_FAILURE(Click("Goal##picker_node"));
        ASSERT_EQ(script->_values.GetEntries().size(), 1u);
        EXPECT_EQ(FindReferencedNode(*_owner, StringView(script->_values.GetEntries().front().value)), &goal);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        const ImGuiItemRecord* const combo = Before("error##");
        ASSERT_NE(combo, nullptr);
        ClickItem(*combo);
        ASSERT_NO_FATAL_FAILURE(Click("fly"));
        EXPECT_EQ(std::get<String>(script->_values.Effective(mode)), "fly");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

}  // namespace BECore::Tests
