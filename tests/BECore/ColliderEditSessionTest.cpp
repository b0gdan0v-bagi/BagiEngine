// A drag of a collider handle without ImGui: the writes into the collider, the phases it tells and where it gives up.

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Scene/SceneCatalog.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <Widgets/Viewport/ColliderEditSession.h>

namespace BECore::Tests {

    namespace {

        /// A node of 40 by 20 whose middle is at (120, 210), so the right side of a box that fits it is at x = 140
        constexpr StringView kBoxNode = R"(<node name="Box"><components><component type="TransformComponent" x="100" y="200"/><component type="RectComponent" width="40" height="20"/>
            <component type="BoxColliderComponent"/></components></node>)";

        constexpr ColliderHandleId kRight{1, 0};
        constexpr Vec2 kOnRight{140.0f, 210.0f};

        struct Told {
            ColliderEditPhase phase;
            const SceneNode* node;
            const ColliderComponent* component;
            ColliderDimensions before;
            ColliderDimensions after;
        };

        class ColliderEditSessionTest : public PhysicsSceneTest, public SubscriptionHolder {
        protected:
            void SetUp() override {
                PhysicsSceneTest::SetUp();
                ASSERT_NO_FATAL_FAILURE(Load(kBoxNode));
                EngineEnvironment::UseSceneManager(_manager);
                Subscribe<ColliderEditEvent, &ColliderEditSessionTest::OnEdit>(this);
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                PhysicsSceneTest::TearDown();
            }

            void OnEdit(const ColliderEditEvent& event) {
                _told.push_back({event.phase, event.node, event.component, event.before, event.after});
            }

            BoxColliderComponent& Box() const {
                return Component<BoxColliderComponent>("Box");
            }

            void ExpectPhases(std::initializer_list<ColliderEditPhase> phases) const {
                ASSERT_EQ(_told.size(), phases.size());
                size_t index = 0;
                for (const ColliderEditPhase phase : phases) {
                    EXPECT_EQ(_told[index].phase, phase) << "event " << index;
                    ++index;
                }
            }

            ColliderEditSession _session;
            Vector<Told> _told;
        };

    }  // namespace

    TEST_F(ColliderEditSessionTest, ADragWritesFromTheSizesOfThePressAndIsCommitted) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Update(Main(), {170.0f, 210.0f}, false);
        _session.Update(Main(), {150.0f, 210.0f}, false);
        _session.Update(Main(), {150.0f, 230.0f}, false);  // along the side: the width stays
        EXPECT_NEAR(Box().GetSize().x, 60.0f, 0.01f);
        EXPECT_EQ(Box().GetSize().y, 0.0f);
        _session.Finish(Main());

        EXPECT_FALSE(_session.IsActive());
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Change, ColliderEditPhase::Commit}));
        EXPECT_EQ(_told.back().node, &Node("Box"));
        EXPECT_EQ(_told.back().component, &Box());
        EXPECT_EQ(_told.back().before.size.x, 0.0f);
        EXPECT_EQ(_told.back().after.size.x, Box().GetSize().x);
    }

    TEST_F(ColliderEditSessionTest, WhatThePressMissedTheHandleByStaysBetweenThem) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight + Vec2{3.0f, 0.0f}, 0.0f));
        _session.Update(Main(), {153.0f, 210.0f}, false);
        EXPECT_NEAR(Box().GetSize().x, 60.0f, 0.01f);
        _session.Abort(&Main());
    }

    TEST_F(ColliderEditSessionTest, ADragThatEndsWhereItBeganLeavesAFittedSizeFittedAndIsCancelled) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Update(Main(), kOnRight, false);
        _session.Update(Main(), {170.0f, 210.0f}, false);
        _session.Update(Main(), kOnRight, false);
        _session.Finish(Main());
        EXPECT_EQ(Box().GetSize().x, 0.0f);
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Change, ColliderEditPhase::Cancel}));
    }

    TEST_F(ColliderEditSessionTest, AnAbortGivesTheStoredSizesBack) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), {1, 1}, {140.0f, 220.0f}, 8.0f));
        _session.Update(Main(), {171.0f, 237.0f}, false);
        EXPECT_NE(Box().GetSize().x, 0.0f);
        _session.Abort(&Main());
        EXPECT_EQ(Box().GetSize().x, 0.0f);
        EXPECT_EQ(Box().GetSize().y, 0.0f);
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Cancel}));
        EXPECT_EQ(_told.back().component, &Box());
    }

    TEST_F(ColliderEditSessionTest, AbortAfterASwitchOfTheActiveSceneGivesTheSizesBack) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Update(Main(), {170.0f, 210.0f}, false);
        ASSERT_TRUE(_manager->AddScene(MakeNewScene("Second"_intern, &Main())));
        _manager->SetActiveScene("Second"_intern);

        _session.Abort(_manager->GetActiveScene());

        EXPECT_EQ(Box().GetSize().x, 0.0f);
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Cancel}));
        EXPECT_EQ(_told.back().component, &Box());
    }

    TEST_F(ColliderEditSessionTest, NothingStartsWithoutTheHandleOrOverAnotherDrag) {
        Insert(
            R"(<node name="Shape"><components><component type="TransformComponent"/><component type="Polygon2DColliderComponent"><points><item x="0" y="0"/><item x="10" y="0"/><item x="0" y="10"/></points></component></components></node>)");
        EXPECT_FALSE(_session.Begin(Main(), Component<Polygon2DColliderComponent>("Shape"), kRight, {}, 0.0f));
        EXPECT_FALSE(_session.Begin(Main(), Box(), {0, 0}, kOnRight, 0.0f));
        EXPECT_TRUE(_told.empty());
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        EXPECT_FALSE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Abort(&Main());
    }

    TEST_F(ColliderEditSessionTest, ANodeRemovedByAClientEndsTheDragAtOnce) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Update(Main(), {170.0f, 210.0f}, false);
        IntrusivePtr<SceneNode> removed(&Node("Box"));
        BoxColliderComponent& collider = Box();
        const float width = collider.GetSize().x;
        Main().GetRootNode().RemoveChild(removed.Get());
        SceneEvents::SceneStructureEditedEvent::Emit(&Main());

        EXPECT_FALSE(_session.IsActive());
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Cancel}));
        EXPECT_EQ(_told.back().node, nullptr);
        EXPECT_EQ(_told.back().component, nullptr);
        // Out of the tree nothing is written
        EXPECT_EQ(collider.GetSize().x, width);
    }

    TEST_F(ColliderEditSessionTest, ARemovedColliderIsNeitherWrittenNorCommitted) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Update(Main(), {170.0f, 210.0f}, false);
        Node("Box").RemoveComponent(PoolString::Intern(BoxColliderComponent::GetStaticTypeName()));
        EXPECT_FALSE(_session.CanContinue(&Main()));
        _session.Update(Main(), {190.0f, 210.0f}, false);
        _session.Finish(Main());
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Cancel}));
        EXPECT_EQ(_told.back().component, nullptr);
    }

    TEST_F(ColliderEditSessionTest, ARestoreOfTheScenesGivesTheSizesBackAndEndsTheDrag) {
        ASSERT_TRUE(_session.Begin(Main(), Box(), kRight, kOnRight, 0.0f));
        _session.Update(Main(), {170.0f, 210.0f}, false);
        ScenesWillRestoreEvent::Emit();
        EXPECT_FALSE(_session.IsActive());
        EXPECT_EQ(Box().GetSize().x, 0.0f);
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({ColliderEditPhase::Begin, ColliderEditPhase::Change, ColliderEditPhase::Cancel}));
    }

}  // namespace BECore::Tests
