// What one terrain tile costs the main thread, by the side of its height map: what it makes itself, and what is left of a tile that was prepared. The case prints one
// line per side; `.claude/rules/perf-project.md` ("terrain-tile") holds the matching regexes. Run it in a Release build, from the build folder:
// `BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter=TerrainTileCostTest.DISABLED_*`

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
// clang-format on
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/NodePreparation.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Terrain/TerrainGeometry.h>
#include <Common/Wait.h>
#include <Physics/Components/TerrainColliderComponent.h>
#include <TaskSystem/TaskManager.h>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSides[] = {129, 257, 513, 1025};
        constexpr int kRuns = 7;
        constexpr float kMetresPerCell = 1.0f;
        constexpr float kMaxHeight = 40.0f;

        /// Hills as the file holds them, so that neighbouring samples differ and Jolt has real heights to compress
        Vector<uint8_t> MakeHills(uint32_t side) {
            Vector<uint8_t> bytes;
            bytes.reserve(size_t{side} * side * 2);
            for (uint32_t row = 0; row < side; ++row) {
                for (uint32_t column = 0; column < side; ++column) {
                    const float wave = std::sin(0.07f * static_cast<float>(column)) * std::cos(0.05f * static_cast<float>(row)) + 0.3f * std::sin(0.41f * static_cast<float>(column + row));
                    const uint16_t sample = static_cast<uint16_t>((wave + 1.3f) / 2.6f * 65535.0f);
                    bytes.push_back(static_cast<uint8_t>(sample & 0xff));
                    bytes.push_back(static_cast<uint8_t>(sample >> 8));
                }
            }
            return bytes;
        }

        /// A road that winds from the -X edge of the tile to the +X edge
        TerrainStrip MakeRoad(float size) {
            constexpr int kSegments = 16;
            TerrainStrip road;
            road.width = 8.0f;
            for (int i = 0; i <= kSegments; ++i) {
                const float share = static_cast<float>(i) / kSegments;
                road.points.push_back({(share - 0.5f) * size, 0.5f * kMaxHeight, 0.2f * size * std::sin(6.0f * share)});
            }
            return road;
        }

        /// A static tile of @p size metres with a collider, and no ground yet
        String TileXml(StringView name, float size) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="TerrainComponent"><size x="{}" y="{}"/></component><component type="TerrainColliderComponent"/></components></node>)",
                          name, size, size);
        }

        /// The median over kRuns runs of @p body in milliseconds, each after an untimed @p prepare
        template <typename TPrepare, typename TBody>
        double MedianMillis(TPrepare&& prepare, TBody&& body) {
            Vector<double> samples;
            samples.reserve(kRuns);
            for (int run = 0; run < kRuns; ++run) {
                prepare();
                const auto start = std::chrono::steady_clock::now();
                body();
                samples.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            std::sort(samples.begin(), samples.end());
            return samples[samples.size() / 2];
        }

    }  // namespace

    class TerrainTileCostTest : public PhysicsContactScene3DTest {};

    TEST_F(TerrainTileCostTest, DISABLED_Insert) {
        for (const uint32_t side : kSides) {
            const float size = kMetresPerCell * static_cast<float>(side - 1);
            const Vector<uint8_t> bytes = MakeHills(side);
            ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, TileXml("Land", size))));
            Step();
            TerrainComponent& ground = Component<TerrainComponent>("Land");

            const auto nothing = [] {};

            HeightField field;
            const double fieldMs = MedianMillis(nothing, [&] {
                std::expected<HeightField, String> read = HeightField::FromR16({bytes.data(), bytes.size()}, {size, size}, 0.0f, kMaxHeight);
                ASSERT_TRUE(read.has_value());
                field = std::move(*read);
            });

            const Vector<TerrainStrip> strips = {MakeRoad(size)};
            HeightField carved;
            const double stripsMs = MedianMillis(nothing, [&] { carved = CarveTerrainStrips(field, {strips.data(), strips.size()}); });
            ASSERT_TRUE(carved.HasBed());

            // What the first draw makes on the CPU when every chunk is near; the upload of the meshes to the GPU is not in it
            size_t vertices = 0;
            const double meshesMs = MedianMillis(nothing, [&] {
                const TerrainChunkGrid grid = MakeTerrainChunkGrid(carved, ground._chunkCells);
                Vector<Aabb> bounds;
                bounds.reserve(size_t{grid.count} * grid.count);
                for (uint32_t row = 0; row < grid.count; ++row) {
                    for (uint32_t column = 0; column < grid.count; ++column) {
                        bounds.push_back(TerrainChunkBounds(carved, grid, column, row));
                        vertices += MakeTerrainChunk(carved, grid, column, row, 0).vertices.size();
                    }
                }
            });
            ASSERT_GT(vertices, 0u);

            // New heights before each run, so that the step makes the shape anew
            const double shapeMs = MedianMillis([&] { ASSERT_TRUE(ground.SetHeights(Vector<float>(carved.Samples().begin(), carved.Samples().end()), side).has_value()); }, [&] { Step(); });
            ASSERT_TRUE(Physics3D().GetState().colliders.Get(Component<TerrainColliderComponent>("Land")).shape != nullptr) << "side " << side;

            // The attach and the first step of a tile whose ground and shape are there. There is no renderer here, so its draw is not in it
            IntrusivePtr<SceneNode> tile;
            const double preparedMs = MedianMillis(
                [&] {
                    if (tile) {
                        Main().RemoveNodeLater(*tile);
                        Step();
                    }
                    XmlDeserializer reader;
                    ASSERT_TRUE(reader.LoadFromString(TileXml("Ready", size)));
                    tile = DeserializeNode(reader, "the prepared tile");
                    ASSERT_TRUE(Require(Require(tile).GetComponent<TerrainComponent>()).SetHeights(Vector<float>(carved.Samples().begin(), carved.Samples().end()), side).has_value());
                    ASSERT_TRUE(WaitUntil([&] {
                        if (TaskScheduler* const scheduler = TaskManager::GetInstance().GetScheduler()) {
                            scheduler->ProcessBackgroundSlices(TaskManager::GetInstance().GetFrameBudget());
                        }
                        return PrepareSubtree(Main(), *tile);
                    }));
                },
                [&] {
                    ASSERT_TRUE(Main().InsertNode(tile));
                    Step();
                });
            ASSERT_TRUE(Physics3D().GetState().colliders.Get(Component<TerrainColliderComponent>("Ready")).shape != nullptr) << "side " << side;

            std::printf("TerrainTileCost side=%u field_ms=%.3f strips_ms=%.3f meshes_ms=%.3f shape_ms=%.3f prepared_ms=%.3f\n", side, fieldMs, stripsMs, meshesMs, shapeMs, preparedMs);
        }
    }

}  // namespace BECore::Tests
