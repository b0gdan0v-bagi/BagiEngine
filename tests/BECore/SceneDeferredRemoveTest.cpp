// Scene::RemoveNodeLater(), which takes a node out only where nothing walks the tree or a list, and Scene::CopyNode() under another parent.

#include "SceneDeferredRemoveTest.h"

#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneReferencesTest.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneDeferredRemoveTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void RemovalProbe::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &RemovalProbe::OnUpdate>(this);
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &RemovalProbe::OnFixedUpdate>(this);
        SubscribeInScene<SceneEvents::SceneSimulationEvent, &RemovalProbe::OnSimulation>(this);
    }

    void RemovalProbe::OnDetached() {
        if (detached) {
            detached();
        }
    }

    void RemovalProbe::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        Call(SceneUpdateKind::Frame);
    }

    void RemovalProbe::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent&) {
        Call(SceneUpdateKind::Fixed);
    }

    void RemovalProbe::OnSimulation(const SceneEvents::SceneSimulationEvent&) {
        Call(SceneUpdateKind::Simulation);
    }

    void RemovalProbe::Call(SceneUpdateKind kind) {
        if (action) {
            action(kind);
        }
    }

    namespace {

        // One pass advances the clock by it, so each runs exactly one fixed step
        constexpr double kStep = 1.0 / 64.0;

        constexpr StringView kNodes = R"(<node name="Board"/>
<node name="Template" refId="bullet"><components><component type="TransformComponent" x="3" y="4"/></components></node>
<node name="Group"><children><node name="First" refId="first"/>
<node name="Second" refId="second"><components><component type="SrLinkComponent" target="third"/></components></node>
<node name="Third" refId="third"/><node name="Plain"/></children></node>)";

        /// The passes of one frame in the order they run
        constexpr SceneUpdateKind kPasses[] = {SceneUpdateKind::Fixed, SceneUpdateKind::Simulation, SceneUpdateKind::Frame};

    }  // namespace

    class SceneDeferredRemoveTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetTime().Reset();
            CoreManager::GetTime().SetFixedDeltaTime(kStep);
            _config = SceneConfigText(kNodes);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(_config.c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetTime().SetFixedDeltaTime(Time::kDefaultFixedDeltaTime);
            CoreManager::GetTime().Reset();
        }

        Scene& Main() const {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(Main().GetRootNode(), name));
        }

        IntrusivePtr<SceneNode> AddProbe(const char* name, SceneNode* parent = nullptr) {
            IntrusivePtr<SceneNode> node = Main().CreateNode(PoolString::Intern(name), parent);
            node->AddComponent(BECore::New<RemovalProbe>());
            return node;
        }

        static RemovalProbe& ProbeOf(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<RemovalProbe>());
        }

        void Pass() {
            CoreManager::GetTime().Advance(kStep);
            _manager->UpdateAll();
        }

        static bool IsIn(const SceneNode& parent, const SceneNode& node) {
            return eastl::any_of(parent.GetChildren().begin(), parent.GetChildren().end(), [&node](const IntrusivePtr<SceneNode>& child) { return child.Get() == &node; });
        }

        String _config;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneDeferredRemoveTest, ARemovalFromAHandlerTakesTheNodeOutAfterThatPass) {
        enum class Target { Own, Sibling, Parent };
        for (size_t at = 0; at < eastl::size(kPasses); ++at) {
            for (const Target target : {Target::Own, Target::Sibling, Target::Parent}) {
                SCOPED_TRACE(Format("pass {} target {}", at, static_cast<int32_t>(target)).c_str());
                // Registered parent, sibling, actor, so they run actor, sibling, parent
                const IntrusivePtr<SceneNode> parent = AddProbe("Parent");
                const IntrusivePtr<SceneNode> sibling = AddProbe("Sibling", parent.Get());
                const IntrusivePtr<SceneNode> actor = AddProbe("Actor", parent.Get());
                SceneNode& removed = target == Target::Own ? *actor : target == Target::Sibling ? *sibling : *parent;

                int32_t parentCalls = 0;
                int32_t siblingCalls = 0;
                int32_t actorCalls = 0;
                ProbeOf(parent).action = [&](SceneUpdateKind) { ++parentCalls; };
                ProbeOf(sibling).action = [&](SceneUpdateKind) { ++siblingCalls; };
                ProbeOf(actor).action = [&](SceneUpdateKind kind) {
                    ++actorCalls;
                    if (kind != kPasses[at]) {
                        return;
                    }
                    Main().RemoveNodeLater(removed);
                    // Still in the tree for whoever walks it, hidden and marked together with what is below
                    EXPECT_TRUE(IsIn(*removed.GetParent(), removed));
                    EXPECT_EQ(actor->IsPendingRemoval(), target != Target::Sibling);
                    EXPECT_FALSE(removed.IsVisible());
                };

                Pass();

                const int32_t all = static_cast<int32_t>(eastl::size(kPasses));
                // A node that is going still hears the rest of the pass that asked
                const int32_t upToThePass = static_cast<int32_t>(at) + 1;
                EXPECT_EQ(actorCalls, target == Target::Sibling ? all : upToThePass);
                EXPECT_EQ(siblingCalls, target == Target::Own ? all : upToThePass);
                EXPECT_EQ(parentCalls, target == Target::Parent ? upToThePass : all);
                EXPECT_EQ(removed.GetParent(), nullptr);
                EXPECT_TRUE(removed.IsPendingRemoval());

                Main().RemoveNodeLater(*parent);
                Pass();
                EXPECT_FALSE(IsIn(Main().GetRootNode(), *parent));
            }
        }
    }

    TEST_F(SceneDeferredRemoveTest, ARemovalAskedFromOnDetachedIsDoneInTheSameRun) {
        constexpr size_t kChain = 8;
        Vector<IntrusivePtr<SceneNode>> chain;
        for (size_t i = 0; i < kChain; ++i) {
            chain.push_back(AddProbe("Link"));
        }
        int32_t detached = 0;
        for (size_t i = 0; i < kChain; ++i) {
            ProbeOf(chain[i]).detached = [this, &chain, &detached, i] {
                ++detached;
                if (i + 1 < chain.size()) {
                    Main().RemoveNodeLater(*chain[i + 1]);
                }
            };
        }
        const IntrusivePtr<SceneNode> witness = AddProbe("Witness");
        size_t seen = 0;
        ProbeOf(witness).action = [&](SceneUpdateKind kind) {
            if (kind == SceneUpdateKind::Fixed) {
                seen = Main().GetRootNode().GetChildren().size();
            }
        };
        const size_t others = Main().GetRootNode().GetChildren().size() - kChain;

        Main().RemoveNodeLater(*chain[0]);
        Pass();

        EXPECT_EQ(detached, static_cast<int32_t>(kChain));
        EXPECT_EQ(seen, others);
    }

    TEST_F(SceneDeferredRemoveTest, ANodeRemovedTwiceAfterItsParentOrByAnotherLeavesOnce) {
        const IntrusivePtr<SceneNode> parent = AddProbe("Parent");
        const IntrusivePtr<SceneNode> child = AddProbe("Child", parent.Get());
        const IntrusivePtr<SceneNode> taken = AddProbe("Taken");
        int32_t parentDetached = 0;
        int32_t childDetached = 0;
        int32_t takenDetached = 0;
        ProbeOf(parent).detached = [&] { ++parentDetached; };
        ProbeOf(child).detached = [&] { ++childDetached; };
        ProbeOf(taken).detached = [&] { ++takenDetached; };

        Main().RemoveNodeLater(*child);
        Main().RemoveNodeLater(*child);
        Main().RemoveNodeLater(*parent);
        Main().RemoveNodeLater(*child);
        Main().RemoveNodeLater(*taken);
        Main().GetRootNode().RemoveChild(taken.Get());
        Pass();

        EXPECT_EQ(parentDetached, 1);
        EXPECT_EQ(childDetached, 1);
        EXPECT_EQ(takenDetached, 1);
        EXPECT_EQ(parent->GetParent(), nullptr);
    }

    TEST_F(SceneDeferredRemoveTest, TheRootAndANodeThatIsOutOfTheSceneAreLeftAlone) {
        const IntrusivePtr<SceneNode> out = Main().CreateNode("Out"_intern);
        Main().GetRootNode().RemoveChild(out.Get());

        Main().RemoveNodeLater(Main().GetRootNode());
        Main().RemoveNodeLater(*out);
        Pass();

        EXPECT_FALSE(Main().GetRootNode().IsPendingRemoval());
        EXPECT_TRUE(Main().GetRootNode().IsVisible());
        EXPECT_FALSE(out->IsPendingRemoval());
        EXPECT_TRUE(out->IsVisible());
    }

    TEST_F(SceneDeferredRemoveTest, ANestedUpdateRemovesNothing) {
        const IntrusivePtr<SceneNode> victim = AddProbe("Victim");
        const IntrusivePtr<SceneNode> actor = AddProbe("Actor");
        bool asked = false;
        bool stayed = false;
        ProbeOf(actor).action = [&](SceneUpdateKind kind) {
            if (kind != SceneUpdateKind::Frame || asked) {
                return;
            }
            asked = true;
            Main().RemoveNodeLater(*victim);
            Main().Update();
            stayed = IsIn(Main().GetRootNode(), *victim);
        };

        Pass();

        EXPECT_TRUE(stayed);
        EXPECT_FALSE(IsIn(Main().GetRootNode(), *victim));
    }

    TEST_F(SceneDeferredRemoveTest, WhileASubtreeLeavesTheSceneRefusesToInsertOrMove) {
        enum class Leaves { Node, Subtree, Scene };
        // The scene last: it takes the manager with it
        for (const Leaves leaves : {Leaves::Node, Leaves::Subtree, Leaves::Scene}) {
            SCOPED_TRACE(Format("leaves {}", static_cast<int32_t>(leaves)).c_str());
            const IntrusivePtr<SceneNode> parent = Main().CreateNode("Parent"_intern);
            const IntrusivePtr<SceneNode> probe = AddProbe("Probe", parent.Get());
            Scene& scene = Main();
            SceneNode& board = Node("Board");
            SceneNode& source = Node("Template");
            const IntrusivePtr<SceneNode> fresh = BECore::New<SceneNode>();
            pugi::xml_document reference;
            reference.append_child("node").append_attribute("ref").set_value("nodes/Any");
            int32_t reads = 0;
            const auto loader = [&reads](StringView, pugi::xml_document& out, String&) {
                ++reads;
                out.append_child("node");
                return true;
            };
            int32_t told = 0;
            ProbeOf(probe).detached = [&] {
                ++told;
                const size_t nodes = CountSubtreeNodes(scene.GetRootNode());
                EXPECT_FALSE(scene.InsertNode(fresh, &board));
                EXPECT_FALSE(scene.InstantiateNode(reference.document_element(), loader, &board));
                EXPECT_FALSE(scene.CopyNode(source, board));
                EXPECT_FALSE(scene.DuplicateNode(source));
                EXPECT_FALSE(scene.MoveNode(source, &board));
                EXPECT_EQ(CountSubtreeNodes(scene.GetRootNode()), nodes);
                EXPECT_EQ(source.GetParent(), &scene.GetRootNode());
            };
            LogRecorder log;

            switch (leaves) {
                case Leaves::Node:
                    parent->RemoveChild(probe.Get());
                    break;
                case Leaves::Subtree:
                    scene.GetRootNode().RemoveChild(parent.Get());
                    break;
                case Leaves::Scene:
                    _manager.Reset();
                    break;
            }

            EXPECT_EQ(told, 1);
            EXPECT_EQ(reads, 0);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'Main'", "a subtree is being removed"}), 5u);
            ProbeOf(probe).detached = {};
            if (leaves != Leaves::Scene) {
                EXPECT_TRUE(scene.MoveNode(source, &board));
                EXPECT_TRUE(scene.MoveNode(source, nullptr));
            }
        }
    }

    TEST_F(SceneDeferredRemoveTest, ARemovalTakesOutTheAskedNodeWhateverItsHookDoesToTheList) {
        const IntrusivePtr<SceneNode> parent = Main().CreateNode("Parent"_intern);
        const IntrusivePtr<SceneNode> first = AddProbe("First", parent.Get());
        const IntrusivePtr<SceneNode> asked = AddProbe("Asked", parent.Get());
        const IntrusivePtr<SceneNode> last = AddProbe("Last", parent.Get());
        ProbeOf(asked).detached = [&] {
            // Enough for the list to move
            for (int i = 0; i < 8; ++i) {
                parent->AddChild("New"_intern);
            }
        };

        parent->RemoveChild(asked.Get());

        EXPECT_EQ(asked->GetParent(), nullptr);
        EXPECT_EQ(parent->GetChildren().size(), 10u);
        EXPECT_TRUE(IsIn(*parent, *first));
        EXPECT_TRUE(IsIn(*parent, *last));

        int32_t told = 0;
        ProbeOf(first).detached = [&] {
            ++told;
            parent->RemoveChild(first.Get());
        };
        parent->RemoveChild(first.Get());

        EXPECT_EQ(told, 1);
        EXPECT_EQ(first->GetParent(), nullptr);
        EXPECT_EQ(parent->GetChildren().size(), 9u);
        EXPECT_TRUE(IsIn(*parent, *last));
    }

    TEST_F(SceneDeferredRemoveTest, AHookThatTakesOutASiblingLeavesEveryComponentToldOnce) {
        constexpr size_t kSiblings = 3;
        constexpr size_t kActor = 1;
        // The one taken out was told before the actor, is the actor, is still to be told
        for (size_t taken = 0; taken < kSiblings; ++taken) {
            SCOPED_TRACE(Format("taken {}", taken).c_str());
            const IntrusivePtr<SceneNode> components = Main().CreateNode("Components"_intern);
            const IntrusivePtr<SceneNode> nodes = Main().CreateNode("Nodes"_intern);
            Vector<IntrusivePtr<RemovalProbe>> probes;
            Vector<IntrusivePtr<SceneNode>> children;
            int32_t componentsTold[kSiblings] = {};
            int32_t childrenTold[kSiblings] = {};
            for (size_t i = 0; i < kSiblings; ++i) {
                probes.push_back(BECore::New<RemovalProbe>());
                components->AddComponent(probes[i]);
                probes[i]->detached = [&, i] {
                    ++componentsTold[i];
                    if (i == kActor) {
                        components->RemoveComponent(*probes[taken]);
                    }
                };
                children.push_back(AddProbe("Child", nodes.Get()));
                ProbeOf(children[i]).detached = [&, i] {
                    ++childrenTold[i];
                    if (i == kActor) {
                        nodes->RemoveChild(children[taken].Get());
                    }
                };
            }

            Main().GetRootNode().RemoveChild(components.Get());
            Main().GetRootNode().RemoveChild(nodes.Get());

            for (size_t i = 0; i < kSiblings; ++i) {
                SCOPED_TRACE(Format("sibling {}", i).c_str());
                EXPECT_EQ(componentsTold[i], 1);
                EXPECT_EQ(childrenTold[i], 1);
            }
        }
    }

    TEST_F(SceneDeferredRemoveTest, AComponentRemovalSurvivesAHookThatEditsTheComponents) {
        const IntrusivePtr<SceneNode> node = Main().CreateNode("Node"_intern);
        const IntrusivePtr<RemovalProbe> asked = BECore::New<RemovalProbe>();
        const IntrusivePtr<RemovalProbe> other = BECore::New<RemovalProbe>();
        node->AddComponent(asked);
        node->AddComponent(other);
        int32_t told = 0;
        asked->detached = [&] {
            ++told;
            node->RemoveComponent(*asked);
            // Enough for the list to move
            for (int i = 0; i < 8; ++i) {
                node->AddComponent(BECore::New<RemovalProbe>());
            }
        };

        node->RemoveComponent(*asked);

        EXPECT_EQ(told, 1);
        EXPECT_EQ(asked->TryGetNode(), nullptr);
        EXPECT_EQ(node->GetComponents().size(), 9u);
        EXPECT_EQ(node->GetComponents().front().Get(), other.Get());
    }

    TEST_F(SceneDeferredRemoveTest, ACopyUnderAnotherParentIsGeneratedUnsavedAndGoneAfterARestore) {
        SceneNode& board = Node("Board");
        SceneNode& source = Node("Template");
        source.SetVisible(false);
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);

        const IntrusivePtr<SceneNode> copy = Main().CopyNode(source, board);
        const IntrusivePtr<SceneNode> named = Main().CopyNode(source, board, 0, "Named"_intern);

        ASSERT_TRUE(copy);
        ASSERT_TRUE(named);
        EXPECT_TRUE(copy->IsGenerated());
        EXPECT_TRUE(copy->IsVisible());
        EXPECT_EQ(copy->GetName(), source.GetName());
        EXPECT_EQ(named->GetName(), "Named"_intern);
        EXPECT_EQ(board.GetChildren().front().Get(), named.Get());
        EXPECT_EQ(copy->GetRefId(), "bullet-2"_intern);
        EXPECT_EQ(named->GetRefId(), "bullet-3"_intern);
        EXPECT_EQ(ComponentTexts(*copy), ComponentTexts(source));

        pugi::xml_document saved;
        ASSERT_TRUE(saved.load_string(_config.c_str()));
        ASSERT_TRUE(WriteSceneToConfig(saved.document_element(), Main()));
        const String text = XmlText(saved);
        EXPECT_EQ(text.find("Named"), String::npos);
        EXPECT_EQ(text.find("bullet-2"), String::npos);

        ASSERT_TRUE(snapshot.Restore(*_manager));
        EXPECT_TRUE(Node("Board").GetChildren().empty());
        EXPECT_NE(FindNodeBelow(Main().GetRootNode(), "Template"), nullptr);
    }

    TEST_F(SceneDeferredRemoveTest, ACopyWithoutAChildBeingRemovedNamesEveryOtherChildAfterItsOwn) {
        SceneNode& group = Node("Group");
        Main().RemoveNodeLater(Node("First"));

        const IntrusivePtr<SceneNode> copy = Main().CopyNode(group, Node("Board"));

        ASSERT_TRUE(copy);
        ASSERT_EQ(copy->GetChildren().size(), 3u);
        const SceneNode& second = *copy->GetChildren()[0];
        EXPECT_EQ(second.GetRefId(), "second-2"_intern);
        EXPECT_EQ(copy->GetChildren()[1]->GetRefId(), "third-2"_intern);
        EXPECT_TRUE(copy->GetChildren()[2]->GetRefId().Empty());
        EXPECT_EQ(Require(second.GetComponent<SrLinkComponent>()).target.GetText(), "third-2"_intern);
    }

    TEST_F(SceneDeferredRemoveTest, ACopyOfACopyIsNumberedFromTheIdOfTheFirstOriginal) {
        SceneNode& board = Node("Board");
        const IntrusivePtr<SceneNode> copy = Main().CopyNode(Node("Template"), board);
        ASSERT_TRUE(copy);

        const IntrusivePtr<SceneNode> again = Main().CopyNode(*copy, board);

        ASSERT_TRUE(again);
        EXPECT_EQ(again->GetRefId(), "bullet-3"_intern);
    }

    TEST_F(SceneDeferredRemoveTest, ACopyOfTheRootOrFromOrIntoATakenOutNodeIsRefused) {
        SceneNode& board = Node("Board");
        const IntrusivePtr<SceneNode> out = Main().CreateNode("Out"_intern);
        Main().GetRootNode().RemoveChild(out.Get());
        const size_t before = Main().GetRootNode().GetChildren().size();

        EXPECT_FALSE(Main().CopyNode(Main().GetRootNode(), board));
        EXPECT_FALSE(Main().CopyNode(*out, board));
        EXPECT_FALSE(Main().CopyNode(board, *out));

        EXPECT_EQ(Main().GetRootNode().GetChildren().size(), before);
        EXPECT_TRUE(board.GetChildren().empty());
    }

}  // namespace BECore::Tests
