// A steady step of a 3D world allocates a few blocks that Jolt asks its allocator hook for, and nothing else: the engine's sync, write-back, contacts, sensors, actions, writes from
// outside, joints and model colliders add none, with any number of bodies. The counts come from the allocation tracker of the macos-profile preset only; the other checks of each case run
// everywhere.

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/AllocCheck.h>
#include <Events/InputEvents.h>
#include <Physics/Components/RevoluteJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Jolt/JoltRuntime.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadySteps = kStepsPerSecond;
        constexpr int kSettle3D = 5 * kStepsPerSecond;
        constexpr uint32_t kBodies = 10;
        /// A ball and a hull made and a pair removed every step: slots of the ring that keep the world's bodies where they are
        constexpr size_t kSpawnRing = 16;

        /// The most blocks one step of the scenes below made with no worker, in three runs: all of them Jolt's own, so a Jolt update may move it (`Jolt/CLAUDE.md`, "Job system")
        constexpr uint64_t kJoltStepAllocationBound = 4;

        /// How many constraints JointedNodes() makes: one for each joint, three for the distance joint with a spring, a limit and a motor
        constexpr size_t kJointConstraints = 8;

        /// A joint of every kind, each with a ball of its own: hung high over the floor from static posts of their own, and one under the ball `Dragged`, which is teleported each step. No
        /// teleport is added for it, since each one costs blocks of Jolt's: the wake of what touches the body, before and after the step
        String JointedNodes() {
            const auto pair = [](StringView name, float x, StringView type, StringView attributes, StringView children = {}) {
                return Format(R"(<node name="{}Post"><components><component type="TransformComponent" x="{}" y="8" z="-8"/><component type="RigidBodyComponent" bodyType="Static"/></components></node>
                    <node name="{}Bob"><components><component type="TransformComponent" x="{}" y="8" z="-8"/><component type="RigidBodyComponent"/>
                    <component type="SphereColliderComponent" radius="0.5"/></components></node>
                    <node name="{}Joint"><components><component type="{}" bodyA="{}Post" bodyB="{}Bob" {}>{}</component></components></node>)",
                              name, x, name, x + 0.5f, name, type, name, name, attributes, children);
            };
            constexpr StringView kTowed = R"(<node name="TowedBob"><components><component type="TransformComponent" x="5" y="2" z="8"/><component type="RigidBodyComponent"/>
                <component type="SphereColliderComponent" radius="0.5"/></components></node>
                <node name="TowedJoint"><components><component type="RevoluteJointComponent" bodyA="Dragged" bodyB="TowedBob"><anchorB x="0" y="3" z="0"/></component></components></node>)";
            return Format("{}{}{}{}{}{}", pair("Spun", -8.0f, "RevoluteJointComponent", R"(enableMotor="true" motorSpeed="1" maxMotorTorque="100")", R"(<anchorB x="-0.5" y="0" z="0"/>)"), kTowed,
                          pair("Slid", -2.0f, "PrismaticJointComponent", R"(enableSpring="true" springHertz="2" targetTranslation="1")", R"(<axis x="0" y="1" z="0"/>)"),
                          pair("Reeled", 1.0f, "DistanceJointComponent", R"(enableSpring="true" springHertz="2" enableLimit="true" maxLength="2" enableMotor="true" maxMotorForce="1")"),
                          pair("Rigid", 4.0f, "WeldJointComponent", {}), pair("Soft", 7.0f, "WeldJointComponent", R"(linearHertz="2" angularHertz="2")"));
        }

        class ContactCounter : public SubscriptionHolder {
        public:
            ContactCounter() {
                Subscribe<PhysicsContactEvent, &ContactCounter::OnContact>(this);
            }

            int Count(PhysicsContactKind kind) const {
                return _counts[static_cast<size_t>(kind)];
            }
            void Reset() {
                _counts = {};
            }

        private:
            void OnContact(const PhysicsContactEvent& event) {
                ++_counts[static_cast<size_t>(event.kind)];
            }

            Array<int, EnumUtils<PhysicsContactKind>::Count()> _counts{};
        };

        class ActionCounter : public SubscriptionHolder {
        public:
            ActionCounter() {
                Subscribe<InputEvents::ActionEvent, &ActionCounter::OnAction>(this);
            }

            int entered = 0;
            int left = 0;
            int hit = 0;

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                entered += event.action == "Entered"_intern ? 1 : 0;
                left += event.action == "Left"_intern ? 1 : 0;
                hit += event.action == "Bounce"_intern ? 1 : 0;
            }
        };

        /// What a window of steps allocated: the most in one step, the sum, and how many of the blocks Jolt asked its allocator hook for
        struct StepAllocations {
            uint64_t most = 0;
            uint64_t total = 0;
            uint64_t joltBlocks = 0;
        };

        class PhysicsAllocation3DTest : public PhysicsModelScene3DTest {
        protected:
            /// Every kind of work of a step on a floor of 20 by 20 metres and a hill of the mesh `bumps.glb` beside it: bodies awake and asleep, a kinematic body, a body under a
            /// parent, a hull and a mesh, a ball dragged in and out of a sensor, a ball that hits as it bounces, reporting contacts and sending actions. @p extra stacks of two balls
            /// stand on a floor of their own, every other stack kept awake, the rest asleep. @p more is nodes of a case's own
            void LoadSteadyScene(uint32_t extra, StringView more = {}) {
                constexpr StringView kTurner = R"(<node name="Turner"><components><component type="TransformComponent" x="6" y="3"/><component type="RigidBodyComponent" bodyType="Kinematic">
                    <angularVelocity x="0" y="1" z="0"/></component><component type="BoxColliderComponent"><size x="3" y="0.2" z="1"/></component></components></node>)";
                const String group =
                    Format(R"(<node name="Group"><components><component type="TransformComponent" x="2"/></components><children>{}</children></node>)", ContactBall3D("Child", 0.0f, 0.5f, {}, {}));
                // Its near side is where the dragged ball reaches only at the farther of its two places
                constexpr StringView kZone = R"(<node name="Zone"><components><component type="TransformComponent" x="7" y="5" z="8"/><component type="RigidBodyComponent" bodyType="Static"/>
                    <component type="BoxColliderComponent" sensor="true" reportContacts="true" enterAction="Entered" exitAction="Left"><size x="2" y="2" z="2"/></component></components></node>)";
                constexpr StringView kDragged = R"(<node name="Dragged"><components><component type="TransformComponent" x="5" y="5" z="8"/>
                    <component type="RigidBodyComponent" gravityScale="0" sleepAllowed="false"/><component type="SphereColliderComponent" radius="0.5"/></components></node>)";
                const String bouncer = ContactBall3D("Bouncer", -8.0f, 3.0f, R"(restitution="1" reportContacts="true" hitAction="Bounce")", R"(sleepAllowed="false")");
                const String crystal = Format(R"(<node name="Crystal"><components><component type="TransformComponent" x="-3" y="0.5" z="3"/><component type="RigidBodyComponent"/>
                    <component type="ConvexHullColliderComponent" model="{}"/></components></node>)",
                                              ModelFile("gem.glb"));
                const String hill = Format(R"(<node name="Hill"><components><component type="TransformComponent" x="20"/><component type="RigidBodyComponent" bodyType="Static"/>
                    <component type="MeshColliderComponent" model="{}"/></components></node>)",
                                           ModelFile("bumps.glb"));
                String nodes = Format("{}{}{}{}{}{}{}{}{}{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Awake", -6.0f, 0.5f, {}, R"(sleepAllowed="false")"), ContactBall3D("Asleep", -4.0f, 0.5f),
                                      kTurner, group, kDragged, kZone, bouncer, crystal, hill, ContactBall3D("OnTheHill", 22.0f, 3.0f));
                nodes += R"(<node name="ExtraFloor"><components><component type="TransformComponent" x="-70" y="-0.5" z="25"/><component type="RigidBodyComponent" bodyType="Static"/>
                    <component type="BoxColliderComponent"><size x="100" y="1" z="40"/></component></components></node>)";
                for (uint32_t i = 0; i < extra; ++i) {
                    const float x = -100.0f + 1.5f * static_cast<float>(i % 40);
                    const float z = 20.0f + 1.5f * static_cast<float>(i / 40);
                    const String body = i % 2 == 0 ? R"(sleepAllowed="false")" : "";
                    for (const float y : {0.5f, 1.6f}) {
                        nodes += Format(R"(<node name="Extra{}_{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/><component type="RigidBodyComponent" {}/>
                            <component type="SphereColliderComponent" radius="0.5"/></components></node>)",
                                        i, y, x, y, z, body);
                    }
                }
                nodes += JointedNodes();
                nodes.append(more.data(), more.size());
                ASSERT_NO_FATAL_FAILURE(Load(nodes));
                // Blocks that a worker's thread asks for are not on the counter of this one
                Physics3D().SetThreadCount(1);
            }

            /// What the outside does in one step: the ball is put to another place, its velocity written, and the motor of a joint is given another speed
            void Drag(int step) {
                const float other = static_cast<float>(step % 2);
                Component<TransformComponent>("Dragged").SetPosition({5.0f + other, 5.0f, 8.0f});
                Component<RigidBodyComponent>("Dragged").SetLinearVelocity({0.0f, 0.0f, other});
                Component<RevoluteJointComponent>("SpunJoint").SetMotorSpeed(1.0f + other);
            }

            /// Steps @p steps with the drag and counts what each allocated
            StepAllocations MeasureSteps(int steps, int first = 0) {
                StepAllocations seen;
                const uint64_t joltBefore = JoltRuntime::GetMemoryStats().allocatedBlocks;
                for (int step = first; step < first + steps; ++step) {
                    const uint64_t made = CountAllocations([&] {
                                              Drag(step);
                                              Step();
                                          }).count;
                    seen.most = eastl::max(seen.most, made);
                    seen.total += made;
                }
                seen.joltBlocks = JoltRuntime::GetMemoryStats().allocatedBlocks - joltBefore;
                return seen;
            }
        };

    }  // namespace

    TEST_F(PhysicsAllocation3DTest, ASteadyStepAllocatesOnlyBlocksJoltAsksItsAllocatorFor) {
        ASSERT_NO_FATAL_FAILURE(LoadSteadyScene(0));
        ContactCounter contacts;
        ActionCounter actions;
        for (int step = 0; step < kSettle3D; ++step) {
            Drag(step);
            Step();
        }
        ASSERT_FALSE(Component<RigidBodyComponent>("Asleep").IsAwake());
        ASSERT_TRUE(Component<RigidBodyComponent>("Awake").IsAwake());
        contacts.Reset();
        actions.entered = actions.left = actions.hit = 0;

        const StepAllocations seen = MeasureSteps(kSteadySteps, kSettle3D);

        EXPECT_EQ(JoltSystem().GetConstraints().size(), kJointConstraints);
        for (const PhysicsContactKind kind : {PhysicsContactKind::SensorBegin, PhysicsContactKind::SensorEnd, PhysicsContactKind::BeginTouch, PhysicsContactKind::EndTouch, PhysicsContactKind::Hit}) {
            EXPECT_GT(contacts.Count(kind), 0) << EnumUtils<PhysicsContactKind>::ToString(kind).data();
        }
        EXPECT_GT(actions.entered, 0);
        EXPECT_GT(actions.left, 0);
        EXPECT_GT(actions.hit, 0);
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(seen.total, seen.joltBlocks) << "a block of the engine's own in a step";
            EXPECT_LE(seen.most, kJoltStepAllocationBound);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST_F(PhysicsAllocation3DTest, ASteadyStepOfRopesAllocatesNothingOfTheEngines) {
        // Laid through the floor, the turning box and the mesh of the hill, so that every step has contacts
        constexpr StringView kRopes = R"(<node name="HookFloor"><components><component type="TransformComponent" x="-2" y="1"/></components></node>
            <node name="HookTurner"><components><component type="TransformComponent" x="6.5" y="4"/></components></node>
            <node name="HookHill"><components><component type="TransformComponent" x="22" y="2.5" z="3"/></components></node>
            <node name="OnFloor"><components><component type="RopeComponent" length="2"><start node="HookFloor"/></component></components></node>
            <node name="OnTurner"><components><component type="RopeComponent" length="2" stiffness="0.5"><start node="HookTurner"/></component></components></node>
            <node name="OnHill"><components><component type="RopeComponent" length="4" segments="32"><start node="HookHill"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(LoadSteadyScene(0, kRopes));
        Drag(0);
        Step();
        ASSERT_EQ(Component<RopeComponent>("OnHill").GetParticles().size(), 33u);
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        for (int step = 1; step < kSettle3D; ++step) {
            Drag(step);
            Step();
        }

        const StepAllocations seen = MeasureSteps(kSteadySteps, kSettle3D);

        EXPECT_EQ(seen.total, seen.joltBlocks) << "a block of the engine's own in a step";
        EXPECT_LE(seen.most, kJoltStepAllocationBound);
    }

    TEST_F(PhysicsAllocation3DTest, TheBlocksOfAStepDoNotGrowWithTheNumberOfBodies) {
        const auto measure = [this](uint32_t extra, uint32_t& bodies) {
            LoadSteadyScene(extra);
            StepAllocations seen;
            if constexpr (AllocTracker::kEnabled) {
                for (int step = 0; step < kSettle3D; ++step) {
                    Drag(step);
                    Step();
                }
                seen = MeasureSteps(kSteadySteps, kSettle3D);
            } else {
                // The bodies are in Jolt after one step
                Step();
            }
            bodies = JoltSystem().GetNumBodies();
            return seen;
        };
        uint32_t fewBodies = 0;
        uint32_t manyBodies = 0;
        const StepAllocations few = measure(kBodies, fewBodies);
        const StepAllocations many = measure(8 * kBodies, manyBodies);

        EXPECT_GT(manyBodies, fewBodies + 100);
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        EXPECT_LE(many.most, few.most + 1);
        EXPECT_LE(many.most, kJoltStepAllocationBound);
        EXPECT_EQ(many.total, many.joltBlocks);
    }

    TEST_F(PhysicsAllocation3DTest, ABallAndAHullMadeAndRemovedEveryStepLeaveNoBodyBehind) {
        ASSERT_NO_FATAL_FAILURE(LoadSteadyScene(0));
        Step();
        const uint32_t base = JoltSystem().GetNumBodies();
        Vector<IntrusivePtr<SceneNode>> ring(2 * kSpawnRing);
        const auto spawn = [&](int step) {
            const size_t slot = static_cast<size_t>(step) % kSpawnRing;
            for (size_t kind = 0; kind < 2; ++kind) {
                IntrusivePtr<SceneNode>& old = ring[2 * slot + kind];
                if (old) {
                    Main().GetRootNode().RemoveChild(old.Get());
                }
                const float x = -9.0f + 0.6f * static_cast<float>(slot);
                const String xml = kind == 0 ? ContactBall3D(Format("Ball{}", slot), x, 2.0f)
                                             : Format(R"(<node name="Gem{}"><components><component type="TransformComponent" x="{}" y="3" z="2"/><component type="RigidBodyComponent"/>
                                                      <component type="ConvexHullColliderComponent" model="{}"/></components></node>)",
                                                      slot, x, ModelFile("gem.glb"));
                pugi::xml_document document;
                ASSERT_TRUE(document.load_buffer(xml.data(), xml.size()));
                old = DeserializeNode(document.document_element(), "test");
                ASSERT_TRUE(Main().InsertNode(old));
            }
        };
        for (int step = 0; step < kSettle3D; ++step) {
            Drag(step);
            ASSERT_NO_FATAL_FAILURE(spawn(step));
            Step();
        }
        // The step that follows a spawn makes the Jolt bodies and restores the shape of the hull, which costs blocks: about 20 per step for a ball and a hull in macos-profile.
        // That is the price of a spawn and not a promise of the steady step, so nothing pins it; the case pins that the world keeps its bodies under the churn
        for (int step = kSettle3D; step < kSettle3D + kSteadySteps; ++step) {
            Drag(step);
            ASSERT_NO_FATAL_FAILURE(spawn(step));
            Step();
        }

        EXPECT_EQ(JoltSystem().GetNumBodies(), base + 2 * kSpawnRing) << "a removed body stayed in Jolt, or a made one did not come";
    }

}  // namespace BECore::Tests
