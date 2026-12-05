#include <BECore/Board/GridZoneComponent.h>
#include <BECore/Board/RingZoneComponent.h>
#include <BECore/Board/RowZoneComponent.h>
#include <BECore/Board/StackZoneComponent.h>
#include <BECore/ItemBoardTestTypes.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Generated/ItemBoardTestTypes.gen.hpp>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 0.001f;
        constexpr Vec2 kItem{20.0f, 30.0f};
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();

        ItemSlotQuery Query(int32_t index, int32_t count, Vec2 area = {}, Vec2 itemSize = kItem) {
            return {.index = index, .count = count, .area = area, .itemSize = itemSize};
        }

        void ExpectAt(const ItemZoneComponent& zone, const ItemSlotQuery& query, float x, float y, float z = 0.0f) {
            const Vec3 at = zone.PlaceSlot(query).position;
            EXPECT_NEAR(at.x, x, kTolerance) << "slot " << query.index << " of " << query.count;
            EXPECT_NEAR(at.y, y, kTolerance) << "slot " << query.index << " of " << query.count;
            EXPECT_NEAR(at.z, z, kTolerance) << "slot " << query.index << " of " << query.count;
        }

        /// Where the top of the item of @p placement points, as a unit vector of the zone
        Vec3 TopOf(const ItemPlacement& placement) {
            return placement.rotation.Rotate({0.0f, -1.0f, 0.0f});
        }

        bool IsFinite(const ItemPlacement& placement) {
            const auto finite = [](const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
            return finite(placement.position) && finite(placement.scale) && std::isfinite(placement.rotation.x) && std::isfinite(placement.rotation.y) && std::isfinite(placement.rotation.z) &&
                   std::isfinite(placement.rotation.w);
        }

        IntrusivePtr<IComponent> LoadComponent(StringView xml) {
            pugi::xml_document document;
            document.load_buffer(xml.data(), xml.size());
            return DeserializeComponent(document.document_element(), "ItemZoneTest");
        }

    }  // namespace

    class ItemZoneTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(ItemZoneTest, ARowStandsWhereItsAlignmentSays) {
        auto row = New<RowZoneComponent>();
        row->SetGap({5.0f, 0.0f});
        const Vec2 area{200.0f, 50.0f};

        // Three items of 20 with two gaps of 5: 70 of the 200
        ExpectAt(*row, Query(0, 3, area), 10.0f, 25.0f);
        ExpectAt(*row, Query(2, 3, area), 60.0f, 25.0f);
        row->SetAlign(RowZoneAlign::Center);
        ExpectAt(*row, Query(0, 3, area), 75.0f, 25.0f);
        ExpectAt(*row, Query(0, 1, area), 100.0f, 25.0f);
        row->SetAlign(RowZoneAlign::End);
        ExpectAt(*row, Query(0, 3, area), 140.0f, 25.0f);
        ExpectAt(*row, Query(2, 3, area), 190.0f, 25.0f);
    }

    TEST_F(ItemZoneTest, ARowWithoutAnAreaGrowsFromTheOriginByItsAlignment) {
        auto row = New<RowZoneComponent>();

        ExpectAt(*row, Query(0, 3), 10.0f, 0.0f);
        ExpectAt(*row, Query(2, 3), 50.0f, 0.0f);
        row->SetAlign(RowZoneAlign::Center);
        ExpectAt(*row, Query(1, 3), 0.0f, 0.0f);
        row->SetAlign(RowZoneAlign::End);
        ExpectAt(*row, Query(2, 3), -10.0f, 0.0f);
    }

    TEST_F(ItemZoneTest, ARowLongerThanItsAreaSqueezesIntoIt) {
        auto row = New<RowZoneComponent>();
        row->SetAlign(RowZoneAlign::Center);
        const Vec2 area{100.0f, 40.0f};

        ExpectAt(*row, Query(0, 9, area), 10.0f, 20.0f);
        ExpectAt(*row, Query(1, 9, area), 20.0f, 20.0f);
        ExpectAt(*row, Query(8, 9, area), 90.0f, 20.0f);
        // One item wider than the area has nothing to squeeze and keeps the alignment
        ExpectAt(*row, Query(0, 1, area, {300.0f, 30.0f}), 50.0f, 20.0f);
        // Items wider than the area stand on one place
        ExpectAt(*row, Query(0, 3, area, {300.0f, 30.0f}), 50.0f, 20.0f);
        ExpectAt(*row, Query(2, 3, area, {300.0f, 30.0f}), 50.0f, 20.0f);
    }

    TEST_F(ItemZoneTest, AGridFillsRowsFromTheTopLeftAndGrowsDown) {
        auto grid = New<GridZoneComponent>();
        grid->SetGrid(3, 0);
        grid->SetGap({2.0f, 4.0f});

        ExpectAt(*grid, Query(0, 8), 10.0f, 15.0f);
        ExpectAt(*grid, Query(2, 8), 54.0f, 15.0f);
        ExpectAt(*grid, Query(3, 8), 10.0f, 49.0f);
        ExpectAt(*grid, Query(7, 8), 32.0f, 83.0f);
        // Rows that were not declared are not squeezed into the area
        ExpectAt(*grid, Query(7, 8, {70.0f, 40.0f}), 32.0f, 83.0f);
    }

    TEST_F(ItemZoneTest, AFlippedGridMirrorsItsDeclaredRowsAndColumns) {
        auto grid = New<GridZoneComponent>();
        grid->SetGrid(8, 8);
        grid->SetFlip(true, true);
        const Vec2 square{10.0f, 10.0f};
        const Vec2 board{80.0f, 80.0f};

        ExpectAt(*grid, Query(0, 1, board, square), 75.0f, 75.0f);
        ExpectAt(*grid, Query(63, 64, board, square), 5.0f, 5.0f);
        ExpectAt(*grid, Query(9, 64, board, square), 65.0f, 65.0f);
        grid->SetFlip(false, true);
        ExpectAt(*grid, Query(9, 64, board, square), 15.0f, 65.0f);
        grid->SetFlip(true, false);
        ExpectAt(*grid, Query(9, 64, board, square), 65.0f, 15.0f);
        // Without declared rows the rows in use are the extent
        grid->SetGrid(2, 0);
        grid->SetFlip(false, true);
        ExpectAt(*grid, Query(0, 5, {}, square), 5.0f, 25.0f);
        ExpectAt(*grid, Query(4, 5, {}, square), 5.0f, 5.0f);
    }

    TEST_F(ItemZoneTest, MoreRowsThanAGridDeclaresSqueezeIntoItsHeight) {
        auto grid = New<GridZoneComponent>();
        grid->SetGrid(2, 2);

        // Five rows in the room of two declared ones: 60 high, so 30 are shared by four steps
        ExpectAt(*grid, Query(0, 10), 10.0f, 15.0f);
        ExpectAt(*grid, Query(8, 10), 10.0f, 45.0f);
        ExpectAt(*grid, Query(2, 10), 10.0f, 22.5f);
        // And in the height of the area where the zone has one
        ExpectAt(*grid, Query(8, 10, {40.0f, 110.0f}), 10.0f, 95.0f);
        // Rows that fit are not spread over the room
        ExpectAt(*grid, Query(4, 6, {40.0f, 500.0f}), 10.0f, 75.0f);
        grid->SetFlip(false, true);
        ExpectAt(*grid, Query(0, 10), 10.0f, 45.0f);
    }

    TEST_F(ItemZoneTest, AStackStepsUpFromTheMiddleOfItsArea) {
        auto stack = New<StackZoneComponent>();
        stack->SetStep({1.0f, -2.0f, 3.0f});

        ExpectAt(*stack, Query(0, 5, {100.0f, 60.0f}), 50.0f, 30.0f);
        ExpectAt(*stack, Query(4, 5, {100.0f, 60.0f}), 54.0f, 22.0f, 12.0f);
        ExpectAt(*stack, Query(2, 5), 2.0f, -4.0f, 6.0f);
    }

    TEST_F(ItemZoneTest, ARingSpreadsItsSlotsOverTheEllipseOfTheArea) {
        auto ring = New<RingZoneComponent>();
        const Vec2 area{200.0f, 100.0f};

        ExpectAt(*ring, Query(0, 4, area), 200.0f, 50.0f);
        ExpectAt(*ring, Query(1, 4, area), 100.0f, 100.0f);
        ExpectAt(*ring, Query(2, 4, area), 0.0f, 50.0f);
        ExpectAt(*ring, Query(3, 4, area), 100.0f, 0.0f);
        // A part of a turn has a slot at each of its ends
        ring->SetArc(180.0f, 180.0f);
        ExpectAt(*ring, Query(0, 3, area), 0.0f, 50.0f);
        ExpectAt(*ring, Query(1, 3, area), 100.0f, 0.0f);
        ExpectAt(*ring, Query(2, 3, area), 200.0f, 50.0f);
        ExpectAt(*ring, Query(0, 1, area), 0.0f, 50.0f);
        ExpectAt(*ring, Query(2, 4), 0.0f, 0.0f);
    }

    TEST_F(ItemZoneTest, AnItemOfARingThatFacesTheCentrePointsItsTopThere) {
        auto ring = New<RingZoneComponent>();
        const Vec2 area{200.0f, 100.0f};
        EXPECT_EQ(ring->PlaceSlot(Query(1, 8, area)).rotation, Quat{});
        ring->SetFaceCentre(true);

        for (int32_t index = 0; index < 8; ++index) {
            const ItemPlacement placement = ring->PlaceSlot(Query(index, 8, area));
            const Vec3 toCentre = (Vec3{100.0f, 50.0f, 0.0f} - placement.position).Normalized();
            EXPECT_NEAR(Dot(TopOf(placement), toCentre), 1.0f, kTolerance) << index;
        }
        // A ring with no area still turns its items as a circle would
        EXPECT_NEAR(TopOf(ring->PlaceSlot(Query(0, 4))).x, -1.0f, kTolerance);
        EXPECT_NEAR(TopOf(ring->PlaceSlot(Query(1, 4))).y, -1.0f, kTolerance);
    }

    TEST_F(ItemZoneTest, ASlotSizeScalesTheItemAndSetsTheRoomItTakes) {
        auto row = New<RowZoneComponent>();
        const ItemPlacement own = row->PlaceSlot(Query(1, 2));
        EXPECT_EQ(own.scale, (Vec3{1.0f, 1.0f, 1.0f}));
        EXPECT_FALSE(own.order.has_value()) << "the order of the slots";

        row->SetSlotSize({40.0f, 0.0f});
        EXPECT_EQ(row->PlaceSlot(Query(1, 2)).scale, (Vec3{2.0f, 1.0f, 1.0f}));
        ExpectAt(*row, Query(1, 2), 60.0f, 0.0f);
        row->SetSlotSize({10.0f, 15.0f});
        EXPECT_EQ(row->PlaceSlot(Query(1, 2)).scale, (Vec3{0.5f, 0.5f, 1.0f}));
        // An item of no size cannot be scaled to a slot, which still takes its room
        EXPECT_EQ(row->PlaceSlot(Query(1, 2, {}, {})).scale, (Vec3{1.0f, 1.0f, 1.0f}));
        ExpectAt(*row, Query(1, 2, {}, {}), 15.0f, 0.0f);
    }

    TEST_F(ItemZoneTest, BadInputGivesFinitePlacements) {
        auto row = New<RowZoneComponent>();
        auto grid = New<GridZoneComponent>();
        auto stack = New<StackZoneComponent>();
        auto ring = New<RingZoneComponent>();
        for (const IntrusivePtr<ItemZoneComponent>& zone :
             {IntrusivePtr<ItemZoneComponent>(row), IntrusivePtr<ItemZoneComponent>(grid), IntrusivePtr<ItemZoneComponent>(stack), IntrusivePtr<ItemZoneComponent>(ring)}) {
            zone->SetSlotSize({kNan, -5.0f});
            zone->SetGap({kInfinity, kNan});
        }
        grid->SetGrid(0, -3);
        grid->SetFlip(true, true);
        stack->SetStep({kNan, kInfinity, -kInfinity});
        ring->SetArc(kNan, kInfinity);
        ring->SetFaceCentre(true);

        const ItemSlotQuery queries[] = {
            Query(-7, -2),
            Query(3, 0, {kNan, -1.0f}, {kInfinity, kNan}),
            Query(std::numeric_limits<int32_t>::max(), 1, {100.0f, 100.0f}),
            Query(0, 0, {}, {}),
        };
        for (const ItemSlotQuery& query : queries) {
            for (const ItemZoneComponent* zone : {static_cast<const ItemZoneComponent*>(row.Get()), static_cast<const ItemZoneComponent*>(grid.Get()),
                                                  static_cast<const ItemZoneComponent*>(stack.Get()), static_cast<const ItemZoneComponent*>(ring.Get())}) {
                EXPECT_TRUE(IsFinite(zone->PlaceSlot(query))) << zone->GetTypeMeta().typeName.data() << " at " << query.index;
            }
        }
        // Fewer than one column is one, and a slot below the first is the first
        grid->SetFlip(false, false);
        grid->SetGap({});
        ExpectAt(*grid, Query(2, 3), 10.0f, 75.0f);
        ExpectAt(*grid, Query(-4, 3), 10.0f, 15.0f);
    }

    TEST_F(ItemZoneTest, TheLayoutVersionMovesWithAChangeAndAWriteFromOutside) {
        auto grid = New<GridZoneComponent>();
        uint32_t version = grid->GetLayoutVersion();
        const auto moved = [&] {
            const bool changed = grid->GetLayoutVersion() != version;
            version = grid->GetLayoutVersion();
            return changed;
        };

        grid->SetGrid(4, 2);
        EXPECT_TRUE(moved());
        grid->SetGrid(4, 2);
        EXPECT_FALSE(moved()) << "the same value again";
        grid->SetFlip(true, false);
        EXPECT_TRUE(moved());
        grid->SetSlotSize({5.0f, 5.0f});
        EXPECT_TRUE(moved());
        grid->SetGap({1.0f, 1.0f});
        EXPECT_TRUE(moved());
        grid->OnPropertyWritten("columns");
        EXPECT_TRUE(moved());
    }

    TEST_F(ItemZoneTest, AGamesLayoutLoadsAsAComponentAndSaysWhenItChanged) {
        const AbstractFactory<IComponent>& factory = AbstractFactory<IComponent>::GetInstance();
        EXPECT_EQ(factory.FindMeta("ItemZoneComponent"), nullptr) << "the base has no layout to make";
        for (const StringView name : {"RowZoneComponent", "GridZoneComponent", "StackZoneComponent", "RingZoneComponent"}) {
            EXPECT_NE(factory.FindMeta(name), nullptr) << name.data();
        }

        const auto loaded = LoadComponent(R"(<component type="DiagonalTestZoneComponent" slotWidth="40" rise="0.5"/>)");
        ASSERT_NE(loaded, nullptr);
        auto* zone = loaded->Cast<DiagonalTestZoneComponent>();
        ASSERT_NE(zone, nullptr);
        ExpectAt(*zone, Query(2, 3), 80.0f, -40.0f);
        EXPECT_EQ(zone->PlaceSlot(Query(2, 3)).order, 0);
        const uint32_t version = zone->GetLayoutVersion();
        zone->SetSpread(10.0f);
        EXPECT_NE(zone->GetLayoutVersion(), version);
        ExpectAt(*zone, Query(2, 3), 100.0f, -50.0f);
    }

    TEST_F(ItemZoneTest, ARowAlignmentLoadsByItsName) {
        const auto loaded = LoadComponent(R"(<component type="RowZoneComponent" align="End" gapX="5"/>)");
        ASSERT_NE(loaded, nullptr);
        const auto* row = loaded->Cast<RowZoneComponent>();
        ASSERT_NE(row, nullptr);

        ExpectAt(*row, Query(1, 2), -10.0f, 0.0f);
        ExpectAt(*row, Query(0, 2), -35.0f, 0.0f);
    }

    TEST_F(ItemZoneTest, EachLayoutSaysHowManyOfItsSlotsAPointerMayHit) {
        constexpr int32_t kMost = std::numeric_limits<int32_t>::max();
        auto row = New<RowZoneComponent>();
        auto grid = New<GridZoneComponent>();
        auto ring = New<RingZoneComponent>();

        // By default the next free one is there too
        EXPECT_EQ(row->CountSlots(Query(0, 0)), 1);
        EXPECT_EQ(row->CountSlots(Query(0, 3)), 4);
        // Declared rows: every cell, and those of the items beyond them
        grid->SetGrid(3, 2);
        EXPECT_EQ(grid->CountSlots(Query(0, 0)), 6);
        EXPECT_EQ(grid->CountSlots(Query(0, 8)), 8);
        // A grid that grows: the rows in use and one more
        grid->SetGrid(3, 0);
        EXPECT_EQ(grid->CountSlots(Query(0, 0)), 3);
        EXPECT_EQ(grid->CountSlots(Query(0, 3)), 6);
        EXPECT_EQ(grid->CountSlots(Query(0, 4)), 9);
        // Another slot of a ring would move them all
        EXPECT_EQ(ring->CountSlots(Query(0, 0)), 1);
        EXPECT_EQ(ring->CountSlots(Query(0, 5)), 5);

        grid->SetGrid(kMost, kMost);
        EXPECT_EQ(grid->CountSlots(Query(0, kMost)), kMost);
        grid->SetGrid(kMost, 0);
        EXPECT_EQ(grid->CountSlots(Query(0, kMost)), kMost);
        EXPECT_EQ(row->CountSlots(Query(0, kMost)), kMost);
        EXPECT_EQ(row->CountSlots(Query(0, -5)), 1);
    }

    TEST_F(ItemZoneTest, PlacingASlotAllocatesNothing) {
        auto row = New<RowZoneComponent>();
        auto grid = New<GridZoneComponent>();
        auto stack = New<StackZoneComponent>();
        auto ring = New<RingZoneComponent>();
        grid->SetGrid(6, 2);
        ring->SetFaceCentre(true);
        float sum = 0.0f;

        ExpectNoAllocations([&] {
            for (int32_t index = 0; index < 100; ++index) {
                const ItemSlotQuery query = Query(index, 100, {300.0f, 200.0f});
                sum += row->PlaceSlot(query).position.x + grid->PlaceSlot(query).position.y + stack->PlaceSlot(query).position.z + ring->PlaceSlot(query).position.x;
            }
        });
        EXPECT_TRUE(std::isfinite(sum));
    }

}  // namespace BECore::Tests
