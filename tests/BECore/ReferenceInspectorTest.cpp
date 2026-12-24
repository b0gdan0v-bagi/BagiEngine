// The inspector's rows of a node and a component reference, of a script's fields too: a pick goes through the ReferenceHost into one history step, and only
// nodes that can be named are offered.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Scene/Scene.h>
#include <BECore/SceneReferencesTest.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/ScriptComponent.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{800.0f, 880.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;

    }  // namespace

    class ReferenceInspectorTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _scene = New<Scene>();
            _scene->Initialize();
            _owner = &Make("Owner");
            _owner->AddComponent(New<SrLinkComponent>());
            _history.Bind(*_scene);
        }

        void TearDown() override {
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        SceneNode& Make(StringView name) {
            const IntrusivePtr<SceneNode> node = _scene->CreateNode(PoolString::Intern(name));
            node->SetGenerated(false);
            return *node;
        }

        SrLinkComponent& Link() {
            return Require(_owner->GetComponent<SrLinkComponent>());
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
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
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The first visible item whose label holds @p part
        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The item submitted before the first visible one whose label holds @p part: a combo records no label of its own
        const ImGuiItemRecord* Before(StringView part) {
            const ImGuiItemRecord* previous = nullptr;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                    return previous;
                }
                previous = &item;
            }
            return nullptr;
        }

        void Press(const ImGuiItemRecord& item) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item.CenterX(), item.CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        bool Click(StringView part) {
            const ImGuiItemRecord* const item = Find(part);
            if (item == nullptr) {
                return false;
            }
            Press(*item);
            return true;
        }

        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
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

        ASSERT_TRUE(Click("target_pick"));
        ASSERT_TRUE(Click("Goal##picker_node"));
        EXPECT_EQ(Link().target.Get(*_owner), &goal);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        ASSERT_TRUE(Click("clear_reference"));
        EXPECT_TRUE(Link().target.IsEmpty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

    TEST_F(ReferenceInspectorTest, AComponentReferenceOffersOnlyTheNodesThatHaveTheComponent) {
        Make("Bare");
        SceneNode& linked = Make("Linked");
        linked.AddComponent(New<SrLinkComponent>());
        Settle();

        ASSERT_TRUE(Click("link_pick"));
        EXPECT_EQ(Find("Bare##picker_node"), nullptr);
        ASSERT_TRUE(Click("Linked##picker_node"));
        EXPECT_EQ(Link().link.Get(*_owner), linked.GetComponent<SrLinkComponent>().Get());
    }

    TEST_F(ReferenceInspectorTest, AGeneratedNodeIsNotOffered) {
        Make("Made").SetGenerated(true);
        Settle();

        ASSERT_TRUE(Click("target_pick"));
        ASSERT_NE(Find("Owner##picker_node"), nullptr);
        EXPECT_EQ(Find("Made##picker_node"), nullptr);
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
        ASSERT_TRUE(Click("values"));

        ASSERT_TRUE(Click("door_pick"));
        ASSERT_TRUE(Click("Goal##picker_node"));
        ASSERT_EQ(script->_values.GetEntries().size(), 1u);
        EXPECT_EQ(FindReferencedNode(*_owner, StringView(script->_values.GetEntries().front().value)), &goal);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

        const ImGuiItemRecord* const combo = Before("error##");
        ASSERT_NE(combo, nullptr);
        Press(*combo);
        ASSERT_TRUE(Click("fly"));
        EXPECT_EQ(std::get<String>(script->_values.Effective(mode)), "fly");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 2u);
    }

}  // namespace BECore::Tests
