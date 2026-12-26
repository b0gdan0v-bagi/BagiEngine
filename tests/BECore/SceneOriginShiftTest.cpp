// The origin of a scene (BECore/Scene/Origin): when it moves, what moves with it, and who is told

#include "SceneOriginShiftTest.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Origin/OriginShift.h>
#include <BECore/Scene/Origin/OriginShiftComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Generated/SceneOriginShiftTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Says when it hears of a shift, on both sides of the move of the transforms
        class OrderSystem final : public SceneSystem {
        public:
            explicit OrderSystem(Scene& /*scene*/) {}

            void BeforeOriginShift(const OriginShift& /*shift*/) override {
                before();
            }
            void OnOriginShift(const OriginShift& /*shift*/) override {
                after();
            }

            MoveOnlyFunction<void()> before;
            MoveOnlyFunction<void()> after;
        };

        /// A system nobody taught about origin shifts
        class SilentSystem final : public SceneSystem {
        public:
            explicit SilentSystem(Scene& /*scene*/) {}
        };

        class ShiftListener : public SubscriptionHolder {
        public:
            ShiftListener() {
                Subscribe<SceneEvents::SceneOriginShiftedEvent, &ShiftListener::OnShift>(this);
            }

            MoveOnlyFunction<void(const Vec3&)> heard;

        private:
            void OnShift(const SceneEvents::SceneOriginShiftedEvent& event) {
                heard(event.offset);
            }
        };

        class SceneOriginShiftTest : public ScriptSceneTest {
        protected:
            SceneOriginShiftTest() : ScriptSceneTest("origin_shift") {}

            /// A node with a transform at (@p x, 0, @p z) and the components @p more
            static String Placed(StringView name, float x, float z = 0.0f, StringView more = {}, StringView children = {}) {
                return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" z="{}"/>{}</components><children>{}</children></node>)", name, x, z, more, children);
            }

            static String Focus(float x, float z = 0.0f, float distance = 100.0f, StringView more = {}) {
                return Placed("Focus", x, z, Format(R"(<component type="OriginShiftComponent" shiftDistance="{}"/>{})", distance, more));
            }

            Scene& Main() {
                return Require(Root().TryGetScene());
            }

            TransformComponent& Transform(StringView node) {
                return Require(Node(node).GetComponent<TransformComponent>());
            }

            Vec3 PositionOf(StringView node) {
                return Transform(node).GetPosition();
            }

            float SceneX(StringView node) {
                return Transform(node).GetWorldMatrix().Column(3).x;
            }
        };

    }  // namespace

    TEST_F(SceneOriginShiftTest, APlaceTensOfKilometresAwayComesBackWithinAMillimetre) {
        Load(Focus(40000.25f, -30000.5f, 1000.0f));
        Frame();

        ASSERT_NE(Main().GetOrigin(), Vec3d{});
        EXPECT_LE(std::hypot(PositionOf("Focus").x, PositionOf("Focus").z), 1000.0f);
        EXPECT_EQ(Main().ToPlace(PositionOf("Focus")), Vec3d(40000.25, 0.0, -30000.5));

        const Vec3d place{40123.4567, 12.3456, -29876.5432};
        const Vec3d back = Main().ToPlace(Main().ToScene(place));
        EXPECT_NEAR(back.x, place.x, 0.001);
        EXPECT_NEAR(back.y, place.y, 0.001);
        EXPECT_NEAR(back.z, place.z, 0.001);
    }

    TEST_F(SceneOriginShiftTest, TheOriginMovesPastTheDistanceAndNotBackAndForth) {
        Load(Focus(100.0f));
        Frame();
        EXPECT_EQ(Main().GetOrigin(), Vec3d{});

        Transform("Focus").SetPosition({71.0f, 5.0f, 71.0f});
        Frame();
        const Vec3d origin = Main().GetOrigin();
        ASSERT_NE(origin, Vec3d{}) << "the distance is that over the ground, past 100 here";
        EXPECT_EQ(origin.y, 0.0);
        EXPECT_EQ(PositionOf("Focus").y, 5.0f);
        EXPECT_EQ(Main().ToPlace(PositionOf("Focus")), Vec3d(71.0, 5.0, 71.0));
        const Vec3 shifted = PositionOf("Focus");

        Frame();
        Frame();
        EXPECT_EQ(Main().GetOrigin(), origin);
        // Back over the line it crossed
        Transform("Focus").SetPosition(shifted - Vec3{2.0f, 0.0f, 2.0f});
        Frame();
        EXPECT_EQ(Main().GetOrigin(), origin);
    }

    TEST_F(SceneOriginShiftTest, ADistanceUnderOneUnitStillSettles) {
        Load(Focus(0.6f, 0.6f, 0.5f));
        Frame();
        const Vec3d origin = Main().GetOrigin();
        Frame();
        Frame();
        EXPECT_EQ(Main().GetOrigin(), origin);
    }

    TEST_F(SceneOriginShiftTest, NodesBelowFollowWithTheirLocalNumbers) {
        const String top = Placed("Top", 500.0f, 0.0f, {}, Placed("Child", 3.0f));
        Load(Format(R"(<node name="Group"><children>{}{}</children></node>{})", top, Placed("Sleeper", 7.0f), Focus(2000.0f)));
        Node("Sleeper").SetVisible(false);
        ASSERT_EQ(SceneX("Child"), 503.0f);

        Frame();

        const float offset = static_cast<float>(Main().GetOrigin().x);
        ASSERT_NE(offset, 0.0f);
        EXPECT_EQ(PositionOf("Child").x, 3.0f);
        EXPECT_EQ(SceneX("Child"), 503.0f - offset);
        EXPECT_EQ(PositionOf("Top").x, 500.0f - offset);
        EXPECT_EQ(PositionOf("Sleeper").x, 7.0f - offset);
    }

    TEST_F(SceneOriginShiftTest, ANodeLaidOutOnTheScreenKeepsItsPlace) {
        constexpr StringView kRect = R"(<component type="RectComponent"/>)";
        constexpr StringView kSpatial = R"(<component type="OriginProbeComponent" spatial="true"/>)";
        Load(Format("{}{}{}{}{}", Placed("Hud", 10.0f, 0.0f, kRect, Placed("Label", 1.0f)), Placed("Camera", 20.0f, 0.0f, R"(<component type="Camera2DComponent"/>)"),
                    Placed("Sign", 30.0f, 0.0f, Format("{}{}", kRect, kSpatial)), Placed("Panel", 40.0f, 0.0f, kRect, Placed("Model", 1.0f, 0.0f, kSpatial)), Focus(2000.0f)));
        Frame();

        const float offset = static_cast<float>(Main().GetOrigin().x);
        ASSERT_NE(offset, 0.0f);
        EXPECT_EQ(PositionOf("Hud").x, 10.0f);
        EXPECT_EQ(PositionOf("Camera").x, 20.0f);
        EXPECT_EQ(PositionOf("Sign").x, 30.0f - offset) << "something spatial on the node";
        EXPECT_EQ(SceneX("Model"), 41.0f - offset) << "something spatial below the node";
    }

    TEST_F(SceneOriginShiftTest, AGroupWithItsScreenLayoutBelowAndABoxlessPictureKeepTheirPlaces) {
        constexpr StringView kRect = R"(<component type="RectComponent"/>)";
        Load(Format("{}{}{}{}", Placed("Group", 10.0f, 0.0f, {}, Placed("Button", 1.0f, 0.0f, kRect)), Placed("Puppet", 20.0f, 0.0f, R"(<component type="SkeletonComponent"/>)"),
                    Placed("Sparks", 30.0f, 0.0f, R"(<component type="ParticleEmitterComponent"/>)"), Focus(2000.0f)));
        Frame();

        ASSERT_NE(Main().GetOrigin().x, 0.0);
        EXPECT_EQ(PositionOf("Group").x, 10.0f);
        EXPECT_EQ(PositionOf("Puppet").x, 20.0f);
        EXPECT_EQ(PositionOf("Sparks").x, 30.0f);
    }

    TEST_F(SceneOriginShiftTest, AFocusThatKeepsItsPlaceMovesNothing) {
        Load(Format("{}{}", Placed("Mesh", 1.0f), Focus(5000.0f, 0.0f, 100.0f, R"(<component type="RectComponent"/>)")));
        Frame();
        Frame();

        EXPECT_EQ(Main().GetOrigin(), Vec3d{});
        EXPECT_EQ(PositionOf("Mesh").x, 1.0f);
    }

    TEST_F(SceneOriginShiftTest, OnlyTheFirstEnabledFocusWithADistanceMovesTheOrigin) {
        const auto focus = [](StringView name, float x, float distance) { return Placed(name, x, 0.0f, Format(R"(<component type="OriginShiftComponent" shiftDistance="{}"/>)", distance)); };
        Load(Format("{}{}{}{}", Placed("Far", 1000000.0f), focus("Off", 900.0f, 100.0f), focus("Zero", 900.0f, 0.0f), focus("Third", 900.0f, 100.0f)));
        Require(Node("Off").GetComponent<OriginShiftComponent>()).SetEnabled(false);

        Frame();
        EXPECT_EQ(Main().GetOrigin(), Vec3d{}) << "the first enabled one asks for none";
        EXPECT_EQ(PositionOf("Far").x, 1000000.0f);

        Main().RemoveNodeLater(Node("Zero"));
        Frame();
        EXPECT_NE(Main().GetOrigin(), Vec3d{});
    }

    TEST_F(SceneOriginShiftTest, SystemsComponentsAndTheEventAreToldAroundTheMove) {
        Load(Format("{}{}", Focus(1000.0f), Placed("Probe", 4.0f, 0.0f, R"(<component type="OriginProbeComponent" enabled="false"/>)")));
        Vector<String> heard;
        const auto note = [this, &heard](StringView who) { heard.push_back(Format("{} {}", who, PositionOf("Probe").x)); };
        auto& system = Main().GetOrMakeSystem<OrderSystem>();
        system.before = [&note] { note("before"); };
        system.after = [&note] { note("system"); };
        Require(Node("Probe").GetComponent<OriginProbeComponent>()).shifted = [&note] { note("component"); };
        ShiftListener listener;
        listener.heard = [&note, &heard](const Vec3& offset) {
            note("event");
            heard.push_back(Format("offset {}", offset.x));
        };

        Frame();
        Frame();

        // 1024 is the multiple of 64, the step of a distance of 100, nearest to 1000
        const Vector<String> expected{"before 4", "component -1020", "system -1020", "event -1020", "offset 1024"};
        EXPECT_EQ(heard, expected);
    }

    TEST_F(SceneOriginShiftTest, ASystemThatDoesNotAnswerIsOneError) {
        Load(Focus(1000.0f));
        static_cast<void>(Main().GetOrMakeSystem<SilentSystem>());
        LogRecorder log;

        Frame();
        Frame();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"OnOriginShift"}), 1u);
    }

    TEST_F(SceneOriginShiftTest, AScriptHearsTheShiftAndConvertsAPlace) {
        WriteScript("shifted.luau", R"(
function S:start() self:on('SceneOriginShiftedEvent', self.shifted) end
function S:shifted(event)
    local focus = self:component('OriginShiftComponent')
    local here = focus:ToScene({ x = 40000, y = 0, z = 0 })
    self:note(`{event.offset.x} {focus:GetOrigin().x} {here.x} {focus:ToPlace(here).x}`)
end)");
        Load(Focus(0.0f, 0.0f, 1000.0f, Format(R"(<component type="ScriptComponent" script="{}"/>)", VirtualPath("shifted.luau"))));
        Frame();
        Transform("Focus").SetPosition({40000.0f, 0.0f, 0.0f});
        Frame();

        EXPECT_EQ(Script("Focus")._error, "");
        EXPECT_EQ(TakeNotes(), "39936 39936 64 40000");
    }

    TEST_F(SceneOriginShiftTest, AShiftOfAWarmTreeAllocatesNothing) {
        Load(Format("{}{}", Placed("Top", 500.0f, 0.0f, {}, Placed("Child", 3.0f)), Focus(1000.0f)));
        SceneX("Child");
        Frame();
        SceneX("Child");
        Transform("Focus").SetPosition({1000.0f, 0.0f, 0.0f});

        const Vec3d origin = Main().GetOrigin();
        ExpectNoAllocations([this] { Frame(); });
        EXPECT_NE(Main().GetOrigin(), origin);
    }

}  // namespace BECore::Tests
