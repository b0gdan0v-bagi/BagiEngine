#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/ItemBoardTestTypes.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A tile with states: `selected` takes half a second and changes the place, a color, the visibility and the width of a mark, and two values that switch
        constexpr StringView kMarkedItem = R"(<node name="Marked"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"><color r="0" g="0" b="0" a="255"/></component>
  <component type="WriteCountTestComponent" label="plain"/>
  <component type="ItemStatesComponent"><states>
    <state name="selected" duration="0.5" ease="Linear" offsetY="-8" offsetZ="4" scale="1.5"><set>
      <override component="QuadRendererComponent" property="color" value="200,100,0,255"/>
      <override component="QuadRendererComponent" property="blend" value="Add"/>
      <override component="WriteCountTestComponent" property="label" value="chosen"/>
      <override node="Mark" value="true"/>
      <override node="Mark" component="RectComponent" property="width" value="14"/>
    </set></state>
    <state name="danger" offsetY="-2" scale="2"><set>
      <override component="QuadRendererComponent" property="color" value="255,0,0,255"/>
      <override component="WriteCountTestComponent" property="label" value="threatened"/>
    </set></state>
    <state name="faded" duration="0.5" ease="Linear" offsetY="-4"><set>
      <override component="QuadRendererComponent" property="color" value="0,0,100,255"/>
      <override node="Mark" component="QuadRendererComponent" property="color.a" value="0"/>
      <override node="Mark" component="RectComponent" property="width" value="8"/>
    </set></state>
  </states><hidden><node value="Mark"/></hidden></component>
</components><children>
  <node name="Mark"><components><component type="TransformComponent"/><component type="RectComponent" width="4" height="4"/><component type="QuadRendererComponent"/></components></node>
</children></node>)";

        /// Everything an override can get wrong, around one that is right
        constexpr StringView kBrokenItem = R"(<node name="Broken"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"><color r="0" g="0" b="0" a="255"/></component>
  <component type="ItemStatesComponent"><states><state name="selected"><set>
    <override node="Nowhere" value="true"/>
    <override component="SpriteRendererComponent" property="spriteId" value="x"/>
    <override component="QuadRendererComponent" property="tint" value="1"/>
    <override component="QuadRendererComponent" property="color" value="red"/>
    <override component="QuadRendererComponent" property="blend" value="Glow"/>
    <override component="TransformComponent" property="x" value="3"/>
    <override value="yes"/>
    <override component="QuadRendererComponent" property="color" value="0,255,0,255"/>
    <override component="RectComponent" property="width" value="wide"/>
  </set></state></states><hidden><node value="Gone"/></hidden></component>
</components></node>)";

        /// A tile whose face is on its root, with a state that writes the sprite of the face and one other property of the sprite
        constexpr StringView kFacedItem = R"(<node name="Faced"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/>
  <component type="ItemFaceComponent" spritePrefix="BoardFace_"/><component type="SpriteRendererComponent"/>
  <component type="ItemStatesComponent"><states><state name="selected"><set>
    <override component="SpriteRendererComponent" property="spriteId" value="x"/>
    <override component="SpriteRendererComponent" property="texturePath" value="x.png"/>
    <override component="SpriteRendererComponent" property="srcRect.w" value="4"/>
    <override component="SpriteRendererComponent" property="flipX" value="true"/>
  </set></state></states></component>
</components></node>)";

        /// Two marks of one name: only a node path tells the second from the first
        constexpr StringView kTwinsItem = R"(<node name="Twins"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/>
  <component type="ItemStatesComponent"><states><state name="selected"><set>
    <override node="Mark[1]" value="false"/>
    <override node="Mark/" component="RectComponent" property="width" value="14"/>
  </set></state></states></component>
</components><children>
  <node name="Mark"><components><component type="TransformComponent"/><component type="RectComponent" width="4" height="4"/></components></node>
  <node name="Mark"><components><component type="TransformComponent"/><component type="RectComponent" width="4" height="4"/></components></node>
</children></node>)";

        constexpr StringView kStateBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Marked"><moves>
  <move from="Hand" to="Discard" duration="0.5" ease="Linear"/>
</moves></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
  <node name="Turned"><components><component type="TransformComponent" x="400" y="100"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

        BoardViewItem InStates(BoardViewItem item, std::initializer_list<PoolString> states) {
            item.states.assign(states.begin(), states.end());
            return item;
        }

        void ExpectColor(const SceneNode& node, int r, int g, int b) {
            const Color color = Require(node.GetComponent<QuadRendererComponent>())._color;
            EXPECT_EQ(static_cast<int>(color.r), r);
            EXPECT_EQ(static_cast<int>(color.g), g);
            EXPECT_EQ(static_cast<int>(color.b), b);
        }

    }  // namespace

    class ItemBoardStateTest : public ItemBoardTestBase {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(ItemBoardTestBase::SetUp());
            _folder.Write("Marked.xml", String(kMarkedItem));
            _folder.Write("Broken.xml", String(kBrokenItem));
            _folder.Write("Faced.xml", String(kFacedItem));
            _folder.Write("Twins.xml", String(kTwinsItem));
        }

        void TearDown() override {
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
        }

        StringView GetBoardNodes() const override {
            return kStateBoardNodes;
        }

        void Step(double seconds) {
            CoreManager::GetTime().Advance(seconds);
            Update();
        }

        [[nodiscard]] SceneNode& MarkOf(uint32_t key) const {
            return Require(FindNodeBelow(ItemNode(key), "Mark"));
        }

        [[nodiscard]] static BlendMode BlendOf(const SceneNode& node) {
            return Require(node.GetComponent<QuadRendererComponent>())._blend;
        }

        [[nodiscard]] static float WidthOf(const SceneNode& node) {
            return Require(node.FindRect()).GetSize().x;
        }

        [[nodiscard]] static WriteCountTestComponent& LabelOf(const SceneNode& node) {
            return Require(node.GetComponent<WriteCountTestComponent>());
        }

        /// The item of @p key is as the file of its prefab makes it, standing with its centre at @p centre
        void ExpectPlain(uint32_t key, Vec2 centre) const {
            ExpectColor(ItemNode(key), 0, 0, 0);
            EXPECT_EQ(BlendOf(ItemNode(key)), BlendMode::Alpha);
            EXPECT_EQ(LabelOf(ItemNode(key)).label, "plain"_intern);
            EXPECT_FALSE(MarkOf(key).IsVisible());
            EXPECT_FLOAT_EQ(WidthOf(MarkOf(key)), 4.0f);
            EXPECT_EQ(ItemNode(key).FindTransform()->GetScale2D(), (Vec2{1.0f, 1.0f}));
            ExpectCentre(key, centre.x, centre.y);
        }
    };

    TEST_F(ItemBoardStateTest, AStateBlendsNumbersAndColorsAndSwitchesTheRestOnItsWayInAndOut) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        ExpectPlain(1, {105.0f, 50.0f});

        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern})});

        // What switches does so as the state starts
        EXPECT_TRUE(MarkOf(1).IsVisible());
        EXPECT_EQ(BlendOf(ItemNode(1)), BlendMode::Add);
        EXPECT_EQ(LabelOf(ItemNode(1)).label, "chosen"_intern);
        ExpectColor(ItemNode(1), 0, 0, 0);
        ExpectCentre(1, 105.0f, 50.0f);

        Step(0.25);
        ExpectColor(ItemNode(1), 100, 50, 0);
        EXPECT_FLOAT_EQ(WidthOf(MarkOf(1)), 9.0f);
        ExpectCentre(1, 105.0f, 46.0f);
        EXPECT_FLOAT_EQ(ItemNode(1).FindTransform()->GetPosition().z, 2.0f);
        EXPECT_FLOAT_EQ(ItemNode(1).FindTransform()->GetScale2D().x, 1.25f);
        Step(0.25);
        ExpectColor(ItemNode(1), 200, 100, 0);
        ExpectCentre(1, 105.0f, 42.0f);
        EXPECT_EQ(Require(_board->FindPlacement(1)).position, (Vec3{105.0f, 50.0f, 0.0f})) << "the place is without what the states add";

        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        Step(0.25);
        EXPECT_TRUE(MarkOf(1).IsVisible());
        EXPECT_EQ(BlendOf(ItemNode(1)), BlendMode::Add);
        ExpectColor(ItemNode(1), 100, 50, 0);
        Step(0.25);
        ExpectPlain(1, {105.0f, 50.0f});
    }

    TEST_F(ItemBoardStateTest, AnOverrideNamesItsNodeByANodePath) {
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0, {}, "Twins"_intern), {"selected"_intern})});

        const auto& marks = ItemNode(1).GetChildren();
        ASSERT_EQ(marks.size(), 2u);
        EXPECT_TRUE(marks[0]->IsVisible());
        EXPECT_FALSE(marks[1]->IsVisible());
        // A `/` after the last name is taken
        EXPECT_FLOAT_EQ(WidthOf(*marks[0]), 14.0f);
        EXPECT_FLOAT_EQ(WidthOf(*marks[1]), 4.0f);
    }

    TEST_F(ItemBoardStateTest, AnItemStaysLiftedWhileItFliesAlongItsOwnAxes) {
        Node("Turned").FindTransform()->SetRotationDegrees(180.0f);
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern}), InStates(MakeBoardItem(2, "Turned"_intern, 0), {"selected"_intern})});

        // A new item is in its states at once, and a turned one is lifted towards its own top
        ExpectCentre(1, 105.0f, 42.0f);
        ExpectCentre(2, 395.0f, 108.0f);

        Show({InStates(MakeBoardItem(1, "Discard"_intern, 0), {"selected"_intern}), InStates(MakeBoardItem(2, "Turned"_intern, 0), {"selected"_intern})});
        Step(0.25);
        ExpectCentre(1, 105.0f, 117.0f);
        Step(0.25);
        ExpectCentre(1, 105.0f, 192.0f);
        EXPECT_FLOAT_EQ(ItemNode(1).FindTransform()->GetScale2D().x, 1.5f);
    }

    TEST_F(ItemBoardStateTest, TheStatesApplyInTheOrderOfThePrefabAndTheirPlacementChangesAddUp) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        // The view names them the other way round; danger takes no time
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"danger"_intern, "selected"_intern})});

        ExpectColor(ItemNode(1), 255, 0, 0);
        EXPECT_EQ(LabelOf(ItemNode(1)).label, "threatened"_intern);
        Step(0.25);
        ExpectColor(ItemNode(1), 255, 0, 0);
        ExpectCentre(1, 105.0f, 44.0f);
        EXPECT_FLOAT_EQ(ItemNode(1).FindTransform()->GetScale2D().x, 2.5f);

        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern})});
        ExpectColor(ItemNode(1), 100, 50, 0);
        EXPECT_EQ(LabelOf(ItemNode(1)).label, "chosen"_intern);

        // A channel of a color is a number of its own
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"faded"_intern})});
        Step(0.25);
        EXPECT_EQ(static_cast<int>(Require(MarkOf(1).GetComponent<QuadRendererComponent>())._color.a), 128);
    }

    TEST_F(ItemBoardStateTest, AMarkOfTheBoardAndTheViewPutAnItemInAStateTogether) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        _board->SetItemState(1, "selected"_intern, true);
        _board->SetItemState(9, "selected"_intern, true);
        Step(0.25);
        Step(0.25);
        ExpectColor(ItemNode(1), 200, 100, 0);

        Show({InStates(MakeBoardItem(1, "Discard"_intern, 0), {"selected"_intern})});
        _board->SetItemState(1, "selected"_intern, false);
        Step(0.25);
        Step(0.25);
        ExpectColor(ItemNode(1), 200, 100, 0);
        _board->SetItemState(1, "selected"_intern, true);
        Show({MakeBoardItem(1, "Discard"_intern, 0, {}, "Broken"_intern)});
        ExpectColor(ItemNode(1), 0, 255, 0);

        // The mark goes with the key
        Show({});
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        ExpectPlain(1, {105.0f, 50.0f});
    }

    TEST_F(ItemBoardStateTest, AnInstanceUsedAgainIsAsItsFileMadeIt) {
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern, "danger"_intern})});
        const IntrusivePtr<SceneNode> first(&ItemNode(1));

        Show({});
        ExpectColor(*first, 0, 0, 0);
        EXPECT_EQ(LabelOf(*first).label, "plain"_intern);

        Show({MakeBoardItem(2, "Hand"_intern, 0)});
        EXPECT_EQ(&ItemNode(2), first.Get());
        ExpectPlain(2, {105.0f, 50.0f});

        // Also one that leaves in the middle of a transition, for one that starts in a state
        Show({InStates(MakeBoardItem(2, "Hand"_intern, 0), {"selected"_intern})});
        Step(0.25);
        Show({});
        Show({MakeBoardItem(3, "Hand"_intern, 0)});
        ExpectPlain(3, {105.0f, 50.0f});
        Step(0.25);
        ExpectPlain(3, {105.0f, 50.0f});
    }

    TEST_F(ItemBoardStateTest, TheDurationScaleAndASleepingBoardReachTheTransitions) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->SetDurationScale(2.0f);
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern})});
        Step(0.25);
        Step(0.25);
        ExpectColor(ItemNode(1), 100, 50, 0);

        _board->SetDurationScale(0.0f);
        Step(0.0);
        ExpectColor(ItemNode(1), 200, 100, 0);

        _board->SetDurationScale(1.0f);
        _board->SetEnabled(false);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->SetEnabled(true);
        ExpectPlain(1, {105.0f, 50.0f});
    }

    TEST_F(ItemBoardStateTest, AHeldBoardBlendsNoStateAndGoesOnFromThereWhenLetGo) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
        Show({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern}), MakeBoardItem(2, "Hand"_intern, 1)});
        Step(0.25);

        _board->SetMotionHeld(true);
        _board->SetItemState(2, "selected"_intern, true);

        // What switches takes no time
        EXPECT_EQ(LabelOf(ItemNode(2)).label, "chosen"_intern);
        EXPECT_FALSE(AsksForFrames(0.25));
        ExpectColor(ItemNode(1), 100, 50, 0);
        ExpectCentre(1, 105.0f, 46.0f);
        ExpectColor(ItemNode(2), 0, 0, 0);
        ExpectCentre(2, 115.0f, 50.0f);

        _board->SetMotionHeld(false);

        EXPECT_TRUE(WantsFrame());
        Step(0.25);
        ExpectColor(ItemNode(1), 200, 100, 0);
        ExpectColor(ItemNode(2), 100, 50, 0);
    }

    TEST_F(ItemBoardStateTest, WhatAStateCannotApplyIsReportedOnceForItsPrefabAndTheRestApplies) {
        LogRecorder log;
        const BoardView view = MakeBoardView({InStates(MakeBoardItem(1, "Hand"_intern, 0, {}, "Broken"_intern), {"selected"_intern, "asleep"_intern}),
                                              InStates(MakeBoardItem(2, "Hand"_intern, 1, {}, "Broken"_intern), {"selected"_intern, "asleep"_intern})});

        _board->Show(view);
        _board->Show(view);
        Step(0.125);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Broken'", "state 'selected'"}), 8u);
        for (const StringView override : {"override 0", "override 1", "override 2", "override 3", "override 4", "override 5", "override 6", "override 8"}) {
            EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Broken'", override}), 1u) << override.data();
        }
        EXPECT_EQ(log.Count(LogLevel::Error, {"hidden", "'Gone'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"has no state 'asleep'"}), 1u);
        ExpectColor(ItemNode(2), 0, 255, 0);
        ExpectCentre(2, 115.0f, 50.0f);
    }

    TEST_F(ItemBoardStateTest, AStateDoesNotOverrideTheSpriteOfAFace) {
        LogRecorder log;
        _board->Show(MakeBoardView({InStates(MakeBoardItem(1, "Hand"_intern, 0, {}, "Faced"_intern), {"selected"_intern})}));
        Step(0.125);
        LogEvent::Flush();

        for (const StringView override : {"override 0", "override 1", "override 2"}) {
            EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Faced'", override, "the sprite of a face is the board's"}), 1u) << override.data();
        }
        const SpriteRendererComponent& sprite = Require(ItemNode(1).GetComponent<SpriteRendererComponent>());
        EXPECT_TRUE(sprite._spriteId.Empty());
        EXPECT_TRUE(sprite._flipX);
    }

    TEST_F(ItemBoardStateTest, ASteadyItemInAStateIsNotWrittenAgain) {
        const BoardView view = MakeBoardView({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"selected"_intern})});
        _board->Show(view);
        Update();
        Draw();
        const int writes = LabelOf(ItemNode(1)).writes;
        const uint32_t builds = GetScene().GetDrawListBuilds();
        const uint64_t resolves = GetScene().GetWorldResolves();

        _board->Show(view);
        Step(0.25);
        Draw();

        EXPECT_EQ(writes, 1);
        EXPECT_EQ(LabelOf(ItemNode(1)).writes, writes);
        EXPECT_EQ(GetScene().GetDrawListBuilds(), builds);
        EXPECT_EQ(GetScene().GetWorldResolves(), resolves);
    }

    TEST_F(ItemBoardStateTest, ARunningTransitionOfNumbersAndColorsAllocatesNothing) {
        const BoardView in = MakeBoardView({InStates(MakeBoardItem(1, "Hand"_intern, 0), {"faded"_intern})});
        const BoardView out = MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->Show(out);
        _board->Show(in);
        Step(0.25);
        Draw();
        Step(0.25);
        _board->Show(out);
        Step(0.25);
        Draw();
        _renderer->calls.reserve(64);

        ExpectNoAllocations([this] {
            Step(0.125);
            Draw();
            Step(0.125);
            Step(0.125);
        });
    }

}  // namespace BECore::Tests
