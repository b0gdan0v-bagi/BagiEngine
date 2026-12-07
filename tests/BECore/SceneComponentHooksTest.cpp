// The hooks of a scene for a subsystem outside BECore: a component leaving, per-scene systems, the simulation pass, the move count and
// the problems a component reports.

#include "SceneComponentHooksTest.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneComponentHooksTest.gen.hpp>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        Vector<String>* g_log = nullptr;

        void Log(String line) {
            if (g_log != nullptr) {
                g_log->push_back(eastl::move(line));
            }
        }

        /// Counts the components that found it while they left
        class LeaveCountSystem : public SceneSystem {
        public:
            explicit LeaveCountSystem(Scene&) {}
            ~LeaveCountSystem() override {
                Log(Format("count dies after {}", left));
            }

            int left = 0;
        };

        class LaterSystem : public SceneSystem {
        public:
            explicit LaterSystem(Scene& scene) {
                scene.GetOrMakeSystem<LeaveCountSystem>();
            }
            ~LaterSystem() override {
                Log("later dies");
            }
        };

        /// A plain subscriber of the events of a fixed step
        class StepListener : public SubscriptionHolder {
        public:
            StepListener() {
                Subscribe<SceneEvents::SceneFixedUpdateEvent, &StepListener::OnFixed>(this);
                Subscribe<SceneEvents::SceneSimulationEvent, &StepListener::OnSimulation>(this);
            }

            float simulationDeltaTime = 0.0f;

        private:
            void OnFixed(const SceneEvents::SceneFixedUpdateEvent&) {
                Log("fixed event");
            }

            void OnSimulation(const SceneEvents::SceneSimulationEvent& event) {
                simulationDeltaTime = event.deltaTime;
                Log("simulation event");
            }
        };

        constexpr double kStep = 1.0 / 64.0;

        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"/>
  <scene type="Scene" name="Idle"/>
</scenes></SceneManager>)";

        constexpr StringView kPlacedNodes = R"(<children><node name="Brick"><components><component type="PlacingProbe"/></components></node></children>)";

    }  // namespace

    void HookProbe::OnAttached() {
        if (GetNode().TryGetScene() != nullptr) {
            SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &HookProbe::OnFixed>(this);
            SubscribeInScene<SceneEvents::SceneSimulationEvent, &HookProbe::OnSimulation>(this);
        }
    }

    void HookProbe::OnDetached() {
        const SceneNode& node = GetNode();
        EXPECT_EQ(node.TryGetScene(), &GetScene()) << "the node has left the live tree already";
        if (const SceneNode* const parent = node.GetParent()) {
            EXPECT_TRUE(eastl::any_of(parent->GetChildren().begin(), parent->GetChildren().end(), [&node](const IntrusivePtr<SceneNode>& child) { return child.Get() == &node; }));
        }
        if (LeaveCountSystem* const system = GetScene().FindSystem<LeaveCountSystem>()) {
            ++system->left;
        }
        Log(Format("{} left {}", node.GetName().CStr(), GetScene().GetName().CStr()));
    }

    void HookProbe::OnFixed(const SceneEvents::SceneFixedUpdateEvent&) {
        Log(Format("{} fixed", GetNode().GetName().CStr()));
        if (onFixed) {
            onFixed();
        }
    }

    void HookProbe::OnSimulation(const SceneEvents::SceneSimulationEvent&) {
        Log(Format("{} simulation", GetNode().GetName().CStr()));
    }

    void PlacingProbe::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        const SceneNode* const parent = node.GetParent();
        problems.Add(ContentSeverity::Warning, "place",
                     Format("{} under {}, {}", node.GetName().CStr(), parent != nullptr ? parent->GetName().CStr() : "nothing", node.TryGetScene() != nullptr ? "in a scene" : "in no scene"));
    }

    class SceneComponentHooksTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetTime().Reset();
            CoreManager::GetTime().SetFixedDeltaTime(kStep);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = BECore::New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            g_log = &_log;
        }

        void TearDown() override {
            g_log = nullptr;
            _manager.Reset();
            CoreManager::GetTime().SetFixedDeltaTime(Time::kDefaultFixedDeltaTime);
            CoreManager::GetTime().Reset();
        }

        Scene& Main() const {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        Scene& Idle() const {
            return Require(_manager->GetSceneByName("Idle"_intern));
        }

        static IntrusivePtr<SceneNode> AddProbe(const char* name, Scene& scene, SceneNode* parent = nullptr) {
            IntrusivePtr<SceneNode> node = scene.CreateNode(PoolString::Intern(name), parent);
            node->AddComponent(BECore::New<HookProbe>());
            return node;
        }

        static void RemoveProbe(SceneNode& node) {
            node.RemoveComponent(PoolString::Intern(HookProbe::GetStaticTypeName()));
        }

        /// A frame of @p steps fixed steps
        void Frame(int steps = 1) {
            CoreManager::GetTime().Advance(kStep * steps);
            _manager->UpdateAll();
        }

        /// The log so far, which starts again
        Vector<String> TakeLog() {
            Vector<String> taken = eastl::move(_log);
            _log.clear();
            return taken;
        }

        IntrusivePtr<SceneManager> _manager;
        Vector<String> _log;
    };

    TEST_F(SceneComponentHooksTest, ARemovedAndAReplacedComponentAreToldOnce) {
        const IntrusivePtr<SceneNode> node = AddProbe("A", Main());
        const IntrusivePtr<HookProbe> first = node->GetComponent<HookProbe>();

        node->AddComponent(BECore::New<HookProbe>());
        EXPECT_EQ(TakeLog(), Vector<String>{"A left Main"});
        EXPECT_EQ(first->TryGetNode(), nullptr);

        RemoveProbe(*node);
        RemoveProbe(*node);
        EXPECT_EQ(TakeLog(), Vector<String>{"A left Main"});
    }

    TEST_F(SceneComponentHooksTest, ARemovedSubtreeIsToldOnceAndNothingInItIsToldAgain) {
        const IntrusivePtr<SceneNode> top = AddProbe("Top", Main());
        const IntrusivePtr<SceneNode> middle = AddProbe("Middle", Main(), top.Get());
        const IntrusivePtr<SceneNode> low = AddProbe("Low", Main(), middle.Get());

        Main().GetRootNode().RemoveChild(top.Get());
        EXPECT_EQ(TakeLog(), (Vector<String>{"Top left Main", "Middle left Main", "Low left Main"}));

        middle->RemoveChild(low.Get());
        RemoveProbe(*middle);
        top->AddComponent(BECore::New<HookProbe>());
        const IntrusivePtr<SceneNode> made = top->AddChild("Made"_intern);
        made->AddComponent(BECore::New<HookProbe>());
        top->RemoveChild(made.Get());
        _manager.Reset();
        EXPECT_EQ(TakeLog(), Vector<String>{});
    }

    TEST_F(SceneComponentHooksTest, ADyingSceneTellsEveryComponentOfItsTreeBeforeItsSystemsDie) {
        Main().GetRootNode().AddComponent(BECore::New<HookProbe>());
        const IntrusivePtr<SceneNode> parent = AddProbe("A", Main());
        const IntrusivePtr<SceneNode> child = AddProbe("B", Main(), parent.Get());
        EXPECT_EQ(Main().FindSystem<LeaveCountSystem>(), nullptr);
        LaterSystem& later = Main().GetOrMakeSystem<LaterSystem>();
        EXPECT_EQ(&Main().GetOrMakeSystem<LaterSystem>(), &later);
        EXPECT_EQ(Main().FindSystem<LaterSystem>(), &later);
        EXPECT_NE(Main().FindSystem<LeaveCountSystem>(), nullptr);
        EXPECT_EQ(Idle().FindSystem<LaterSystem>(), nullptr);

        _manager.Reset();

        // The system the later one asked for in its constructor was made first, so it dies last
        EXPECT_EQ(TakeLog(), (Vector<String>{"Root left Main", "A left Main", "B left Main", "later dies", "count dies after 3"}));
        EXPECT_EQ(child->TryGetScene(), nullptr);
    }

    TEST_F(SceneComponentHooksTest, AMoveTellsNothingAndIsCounted) {
        const IntrusivePtr<SceneNode> first = Main().CreateNode("First"_intern);
        const IntrusivePtr<SceneNode> moved = AddProbe("Moved", Main());
        const uint64_t before = Main().GetMoveCount();

        ASSERT_TRUE(Main().MoveNode(*moved, first.Get()));
        ASSERT_TRUE(Main().MoveNode(*moved, nullptr, 0));
        EXPECT_EQ(Main().GetMoveCount(), before + 2);
        EXPECT_FALSE(Main().MoveNode(*moved, moved.Get()));
        EXPECT_EQ(Main().GetMoveCount(), before + 2);
        EXPECT_EQ(TakeLog(), Vector<String>{});
    }

    TEST_F(SceneComponentHooksTest, ANodeThatWasOnlyReadTellsNothing) {
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(R"(<node name="Read"><components><component type="HookProbe"/></components></node>)"));
        IntrusivePtr<SceneNode> node = DeserializeNode(document.document_element(), "test");
        ASSERT_TRUE(node->GetComponent<HookProbe>());
        node->RemoveComponent(PoolString::Intern(HookProbe::GetStaticTypeName()));
        node->AddComponent(BECore::New<HookProbe>());
        node.Reset();

        // The check of a node file reads a tree and links its parents, which attaches nothing
        ContentFindings findings;
        ValidateNodeFileContent(
            "nodes/Read"_intern,
            Format(R"(<node name="Read" contentVersion="{}"><children><node name="Below"><components><component type="HookProbe"/></components></node></children></node>)", kContentVersion), {},
            findings);

        EXPECT_EQ(TakeLog(), Vector<String>{});
    }

    TEST_F(SceneComponentHooksTest, TheSimulationPassOfAStepFollowsItsWholeFixedPass) {
        const IntrusivePtr<SceneNode> node = AddProbe("A", Main());
        const StepListener listener;
        EXPECT_EQ(Main().GetUpdaterCount(SceneUpdateKind::Simulation), 1u);

        Frame(2);

        const Vector<String> step = {"A fixed", "fixed event", "A simulation", "simulation event"};
        Vector<String> twice = step;
        twice.insert(twice.end(), step.begin(), step.end());
        EXPECT_EQ(TakeLog(), twice);
        EXPECT_EQ(listener.simulationDeltaTime, static_cast<float>(kStep));
    }

    TEST_F(SceneComponentHooksTest, OnlyAnEnabledComponentOfTheActiveSceneRunsInTheSimulationPass) {
        const IntrusivePtr<SceneNode> awake = AddProbe("Awake", Main());
        const IntrusivePtr<SceneNode> asleep = AddProbe("Asleep", Main());
        const IntrusivePtr<SceneNode> idle = AddProbe("Idle", Idle());
        Require(asleep->GetComponent<HookProbe>()).SetEnabled(false);

        Frame();
        EXPECT_EQ(TakeLog(), (Vector<String>{"Awake fixed", "Awake simulation"}));

        Main().GetRootNode().RemoveChild(awake.Get());
        EXPECT_EQ(Main().GetUpdaterCount(SceneUpdateKind::Simulation), 1u);
    }

    TEST_F(SceneComponentHooksTest, AComponentAFixedHandlerRemovesDoesNotRunInTheSimulationPass) {
        const IntrusivePtr<SceneNode> remover = AddProbe("Remover", Main());
        // Added last, so it runs first: its own fixed pass is over when it is removed
        const IntrusivePtr<SceneNode> removed = AddProbe("Removed", Main());
        Require(remover->GetComponent<HookProbe>()).onFixed = [this, &removed] { RemoveProbe(*removed); };

        Frame();

        EXPECT_EQ(TakeLog(), (Vector<String>{"Removed fixed", "Remover fixed", "Removed left Main", "Remover simulation"}));
    }

    TEST_F(SceneComponentHooksTest, AProblemAComponentReportsIsAFindingOfASceneAndOfANodeFile) {
        const IntrusivePtr<SceneNode> wall = Main().CreateNode("Wall"_intern);
        wall->SetGenerated(false);
        const IntrusivePtr<SceneNode> brick = Main().CreateNode("Brick"_intern, wall.Get());
        brick->SetGenerated(false);
        brick->AddComponent(BECore::New<PlacingProbe>());

        ContentFindings inScene;
        ValidateSceneContent(Main(), {}, inScene);

        ASSERT_EQ(inScene.GetKept().size(), 1u);
        const ContentFinding& live = inScene.GetKept().front();
        EXPECT_EQ(live.kind, ContentFindingKind::Component);
        EXPECT_EQ(live.severity, ContentSeverity::Warning);
        EXPECT_EQ(live.node, "Wall/Brick");
        EXPECT_EQ(live.id, brick->GetRuntimeId());
        EXPECT_EQ(live.component, "PlacingProbe");
        EXPECT_EQ(live.field, "place");
        EXPECT_EQ(live.message, "Brick under Wall, in a scene");

        ContentFindings inFile;
        ValidateNodeFileContent("nodes/Wall"_intern, Format(R"(<node name="Wall" contentVersion="{}">{}</node>)", kContentVersion, kPlacedNodes), {}, inFile);

        ASSERT_EQ(inFile.GetKept().size(), 1u);
        const ContentFinding& read = inFile.GetKept().front();
        EXPECT_EQ(read.kind, ContentFindingKind::Component);
        EXPECT_EQ(read.node, "Brick");
        EXPECT_EQ(read.id, 0u);
        EXPECT_EQ(read.message, "Brick under Wall, in no scene");
    }

}  // namespace BECore::Tests
