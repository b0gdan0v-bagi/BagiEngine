#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <gtest/gtest.h>

// What a board with many items costs a frame. The case prints one line per size; `.claude/rules/perf-project.md` ("item-board") holds the matching regexes. Run it in macos-release:
// `BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter=ItemBoardCostTest.DISABLED_*` from the build folder.

namespace BECore::Tests {

    namespace {

        /// Four grids side by side, so that a view spreads over several zones; a move within a grid outlasts every timed frame
        constexpr StringView kCostBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"><moves>
  <move from="North" to="North" duration="1000" ease="Linear" arc="20"/>
  <move from="East" to="East" duration="1000" ease="Linear" arc="20"/>
  <move from="South" to="South" duration="1000" ease="Linear" arc="20"/>
  <move from="West" to="West" duration="1000" ease="Linear" arc="20"/>
</moves></component></components><children>
  <node name="North"><components><component type="TransformComponent" x="0"/><component type="GridZoneComponent" columns="25" slotWidth="10" slotHeight="20"/></components></node>
  <node name="East"><components><component type="TransformComponent" x="300"/><component type="GridZoneComponent" columns="25" slotWidth="10" slotHeight="20"/></components></node>
  <node name="South"><components><component type="TransformComponent" x="600"/><component type="GridZoneComponent" columns="25" slotWidth="10" slotHeight="20"/></components></node>
  <node name="West"><components><component type="TransformComponent" x="900"/><component type="GridZoneComponent" columns="25" slotWidth="10" slotHeight="20"/></components></node>
</children></node>)";

        constexpr uint32_t kZones = 4;
        constexpr uint32_t kSizes[] = {144, 1000};  // a table of tiles, and far more than a table holds; both split evenly over the zones
        constexpr int kWarmUpFrames = 20;
        constexpr int kTimedFrames = 201;
        constexpr uint32_t kHitPoints = 32;  // one sample of the hit test asks this many points, each over another item
        constexpr double kFrameSeconds = 1.0 / 60.0;

        /// @p count items dealt over the zones; @p shift moves every item that many slots on within its zone, round its end
        BoardView MakeDealtView(uint32_t count, uint32_t shift) {
            const PoolString zones[kZones] = {"North"_intern, "East"_intern, "South"_intern, "West"_intern};
            const uint32_t perZone = count / kZones;
            BoardView view;
            view.items.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                view.items.push_back(MakeBoardItem(i + 1, zones[i % kZones], static_cast<int32_t>((i / kZones + shift) % perZone)));
            }
            return view;
        }

        /// The median over kTimedFrames runs of @p body, after the warm-up, in microseconds
        template <typename TBody>
        double MedianMicros(TBody&& body) {
            Vector<double> samples;
            samples.reserve(kTimedFrames);
            for (int frame = 0; frame < kWarmUpFrames + kTimedFrames; ++frame) {
                const auto start = std::chrono::steady_clock::now();
                body();
                const double micros = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                if (frame >= kWarmUpFrames) {
                    samples.push_back(micros);
                }
            }
            std::sort(samples.begin(), samples.end());
            return samples[samples.size() / 2];
        }

    }  // namespace

    class ItemBoardCostTest : public ItemBoardTestBase {
    protected:
        void TearDown() override {
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        StringView GetBoardNodes() const override {
            return kCostBoardNodes;
        }

        void StepFrame() {
            CoreManager::GetTime().Advance(kFrameSeconds);
            Update();
        }

        /// Draws into the recorder, which keeps its storage: what it records is part of the frame's time
        void DrawFrame() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }
    };

    TEST_F(ItemBoardCostTest, DISABLED_Frames) {
        for (const uint32_t count : kSizes) {
            const BoardView resting = MakeDealtView(count, 0);
            const BoardView shifted = MakeDealtView(count, 1);
            _board->Show(resting);
            _board->FinishMoves();
            ASSERT_EQ(_board->GetItemCount(), count);

            const double steadyMicros = MedianMicros([this] {
                StepFrame();
                DrawFrame();
            });
            const double updateMicros = MedianMicros([this] { StepFrame(); });
            const double showMicros = MedianMicros([this, &resting] { _board->Show(resting); });

            Vector<BoardRay> rays;
            for (uint32_t i = 0; i < kHitPoints; ++i) {
                rays.push_back(BoardRay::ThroughScenePoint(CentreOf(1 + i * (count / kHitPoints))));
            }
            uint32_t hits = 0;
            const double hitMicros = MedianMicros([this, &rays, &hits] {
                for (const BoardRay& ray : rays) {
                    const Optional<BoardHit> hit = _board->HitTest(ray, 0, [](const BoardHit&) { return true; });
                    hits += hit && hit->key != 0 ? 1 : 0;
                }
            });
            EXPECT_EQ(hits, static_cast<uint32_t>(kWarmUpFrames + kTimedFrames) * kHitPoints) << "every ray is over an item";

            _board->Show(shifted);
            const double movingMicros = MedianMicros([this] {
                StepFrame();
                DrawFrame();
            });
            for (uint32_t key = 1; key <= count; ++key) {
                ASSERT_TRUE(_board->IsMoving(key)) << "item " << key;
            }
            _board->FinishMoves();

            std::printf("ItemBoardCost items=%u steady_us=%.2f update_us=%.2f show_us=%.2f moving_us=%.2f hit_us=%.3f\n", count, steadyMicros, updateMicros, showMicros, movingMicros,
                        hitMicros / kHitPoints);
        }
    }

}  // namespace BECore::Tests
