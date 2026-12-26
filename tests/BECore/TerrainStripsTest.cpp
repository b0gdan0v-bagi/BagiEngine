#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <Common/Require.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 65;
        constexpr uint32_t kChunkCells = 16;
        constexpr float kTolerance = 1e-4f;

        /// 128 x 96 metres of hills far higher than the strips are deep, so a triangle that leaves the bed shows
        HeightField MakeHills() {
            Vector<float> samples;
            samples.reserve(size_t{kSide} * kSide);
            for (uint32_t row = 0; row < kSide; ++row) {
                for (uint32_t column = 0; column < kSide; ++column) {
                    const float hill = 9.0f * std::sin(static_cast<float>(column) * 0.33f) * std::cos(static_cast<float>(row) * 0.27f);
                    samples.push_back(hill + static_cast<float>((column * 7919 + row * 104729) % 13) * 0.3f);
                }
            }
            return Require(HeightField::FromSamples(std::move(samples), kSide, {128.0f, 96.0f}));
        }

        TerrainStrip MakeStrip(Vector<Vec3> points, float width = 6.0f) {
            TerrainStrip strip;
            strip.points = std::move(points);
            strip.width = width;
            strip.depth = 0.5f;
            strip.shoulder = 4.0f;
            return strip;
        }

        HeightField Carve(const HeightField& field, const Vector<TerrainStrip>& strips) {
            return CarveTerrainStrips(field, {strips.data(), strips.size()});
        }

        /// How far in X and Z @p point is from the strip's line, and the height of the line there
        struct Nearest {
            float distance = std::numeric_limits<float>::max();
            float height = 0.0f;
        };

        Nearest FindNearest(const TerrainStrip& strip, const Vec3& point) {
            Nearest nearest;
            for (size_t i = 0; i + 1 < strip.points.size(); ++i) {
                const Vec3 from = strip.points[i];
                const Vec3 along = strip.points[i + 1] - from;
                const float share = std::clamp(((point.x - from.x) * along.x + (point.z - from.z) * along.z) / (along.x * along.x + along.z * along.z), 0.0f, 1.0f);
                const float distance = std::hypot(point.x - (from.x + share * along.x), point.z - (from.z + share * along.z));
                if (distance < nearest.distance) {
                    nearest = {distance, from.y + share * along.y};
                }
            }
            return nearest;
        }

        /// At every level of every chunk, all that is drawn inside the strip's width, walls too, is below the line
        void ExpectGroundBelow(const HeightField& field, const TerrainStrip& strip) {
            constexpr int kSteps = 6;  // of the points tried across a triangle
            const TerrainChunkGrid grid = MakeTerrainChunkGrid(field, kChunkCells);
            for (uint32_t level = 0; level <= grid.maxLevel; ++level) {
                size_t tried = 0;
                size_t above = 0;
                float worst = 0.0f;
                for (uint32_t row = 0; row < grid.count; ++row) {
                    for (uint32_t column = 0; column < grid.count; ++column) {
                        const MeshData mesh = MakeTerrainChunk(field, grid, column, row, level);
                        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                            const Vec3 a = At(mesh.vertices, mesh.indices[i]).position;
                            const Vec3 b = At(mesh.vertices, mesh.indices[i + 1]).position;
                            const Vec3 c = At(mesh.vertices, mesh.indices[i + 2]).position;
                            for (int u = 0; u <= kSteps; ++u) {
                                for (int v = 0; u + v <= kSteps; ++v) {
                                    const Vec3 point = a + (b - a) * (static_cast<float>(u) / kSteps) + (c - a) * (static_cast<float>(v) / kSteps);
                                    const Nearest nearest = FindNearest(strip, point);
                                    if (nearest.distance > strip.width * 0.5f) {
                                        continue;
                                    }
                                    ++tried;
                                    if (point.y >= nearest.height) {
                                        ++above;
                                        worst = std::max(worst, point.y - nearest.height);
                                    }
                                }
                            }
                        }
                    }
                }
                EXPECT_GT(tried, 0u) << "level " << level;
                EXPECT_EQ(above, 0u) << "level " << level << ", by up to " << worst << " m";
            }
        }

    }  // namespace

    TEST(TerrainStripsTest, TheBedIsCutAndFilledToTheDepthBelowTheLine) {
        const HeightField hills = MakeHills();
        const TerrainStrip strip = MakeStrip({{-60.0f, 1.0f, 0.0f}, {60.0f, 1.0f, 0.0f}});

        const HeightField carved = Carve(hills, {strip});

        for (uint32_t column = 8; column < kSide - 8; ++column) {
            // Rows are 1.5 m apart: two on either side of the middle one lie within the width
            for (uint32_t row = 30; row <= 34; ++row) {
                EXPECT_NEAR(carved.Sample(column, row), 0.5f, kTolerance) << column << " " << row;
            }
            EXPECT_EQ(carved.Sample(column, 0), hills.Sample(column, 0)) << column;
            // 7.5 m off the line: past the bed, which ends at 5.5 m, and before the shoulder ends at 9.5 m
            const float natural = hills.Sample(column, 37);
            const float shoulder = carved.Sample(column, 37);
            EXPECT_NEAR(shoulder, std::lerp(0.5f, natural, 0.5f), 0.01f) << column;
        }
    }

    TEST(TerrainStripsTest, ALaterStripWinsAndNoShoulderRaisesABed) {
        const HeightField hills = MakeHills();
        const TerrainStrip low = MakeStrip({{-60.0f, -2.0f, 0.0f}, {60.0f, -2.0f, 0.0f}});
        const TerrainStrip high = MakeStrip({{0.0f, 5.0f, -40.0f}, {0.0f, 5.0f, 40.0f}});

        const HeightField carved = Carve(hills, {low, high});

        EXPECT_NEAR(carved.HeightAt(0.0f, 0.0f).value_or(0.0f), 4.5f, kTolerance);
        // In the later one's shoulder and the earlier one's bed
        EXPECT_NEAR(carved.HeightAt(8.0f, 0.0f).value_or(0.0f), -2.5f, kTolerance);
    }

    TEST(TerrainStripsTest, AStripWithoutALineShapesNothing) {
        const HeightField hills = MakeHills();

        const HeightField carved = Carve(hills, {MakeStrip({{0.0f, -30.0f, 0.0f}})});

        EXPECT_FALSE(carved.HasBed());
        EXPECT_TRUE(std::equal(carved.Samples().begin(), carved.Samples().end(), hills.Samples().begin()));
    }

    TEST(TerrainStripsTest, TheGroundStaysBelowAStraightStripAtEveryLevel) {
        // Across the diagonals of the cells, where a triangle reaches farthest from the line
        const TerrainStrip strip = MakeStrip({{-50.0f, 0.0f, 40.0f}, {50.0f, 0.0f, -40.0f}});

        ExpectGroundBelow(Carve(MakeHills(), {strip}), strip);
    }

    TEST(TerrainStripsTest, TheGroundStaysBelowACurvedStripAtEveryLevel) {
        Vector<Vec3> points;
        for (int i = 0; i <= 24; ++i) {
            const float angle = static_cast<float>(i) * 0.2f;
            points.push_back({30.0f * std::cos(angle), -1.0f, 30.0f * std::sin(angle)});
        }
        const TerrainStrip strip = MakeStrip(std::move(points));

        ExpectGroundBelow(Carve(MakeHills(), {strip}), strip);
    }

    TEST(TerrainStripsTest, TheGroundStaysBelowASlopedStripAtEveryLevel) {
        // 0.12 m of rise per metre: 0.3 m over the diagonal of a cell, under the depth of the bed
        const TerrainStrip strip = MakeStrip({{-50.0f, -6.0f, -10.0f}, {0.0f, 0.0f, 10.0f}, {50.0f, 6.0f, -10.0f}});

        ExpectGroundBelow(Carve(MakeHills(), {strip}), strip);
    }

    TEST(TerrainStripsTest, TheWallsOfATileBorderStayBelowAStripOverAndAlongIt) {
        const TerrainStrip over = MakeStrip({{-70.0f, 0.0f, 10.0f}, {70.0f, 0.0f, -10.0f}});
        const TerrainStrip along = MakeStrip({{-62.0f, -4.0f, -50.0f}, {-62.0f, -4.0f, 50.0f}});

        for (const TerrainStrip& strip : {over, along}) {
            ExpectGroundBelow(Carve(MakeHills(), {strip}), strip);
        }
    }

    TEST(TerrainStripsTest, EverySkirtOfACarvedTileReachesAsDeepAsItsStripsCut) {
        const HeightField carved = Carve(MakeHills(), {MakeStrip({{-60.0f, -20.0f, -40.0f}, {-40.0f, -20.0f, -40.0f}})});
        const TerrainChunkGrid grid = MakeTerrainChunkGrid(carved, kChunkCells);
        ASSERT_GT(carved.CutDepth(), 10.0f);

        // The chunk across the tile from the strip, whose own edges need far less
        const MeshData mesh = MakeTerrainChunk(carved, grid, grid.count - 1, grid.count - 1, 0);

        const Vec3 corner = At(mesh.vertices, 0).position;
        float lowest = corner.y;
        for (const Vertex3D& vertex : mesh.vertices) {
            if (vertex.position.x == corner.x && vertex.position.z == corner.z) {
                lowest = std::min(lowest, vertex.position.y);
            }
        }
        EXPECT_GE(corner.y - lowest, carved.CutDepth());
    }

}  // namespace BECore::Tests
