#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <Common/Require.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 65;
        constexpr uint32_t kChunkCells = 16;
        constexpr float kTolerance = 1e-4f;

        /// Rolling hills with a ripple from sample to sample, so every level of detail leaves the full-resolution line
        HeightField MakeHills() {
            Vector<float> samples;
            samples.reserve(size_t{kSide} * kSide);
            for (uint32_t row = 0; row < kSide; ++row) {
                for (uint32_t column = 0; column < kSide; ++column) {
                    const float hill = 6.0f * std::sin(static_cast<float>(column) * 0.21f) * std::cos(static_cast<float>(row) * 0.16f);
                    samples.push_back(hill + static_cast<float>((column * 7919 + row * 104729) % 13) * 0.2f);
                }
            }
            return Require(HeightField::FromSamples(std::move(samples), kSide, {128.0f, 96.0f}));
        }

        /// The highest and the lowest vertex of a mesh at one place along an edge of its chunk: the ground and the foot of the skirt
        struct EdgePoint {
            float along;
            float top;
            float bottom;
        };

        Vector<EdgePoint> EdgeProfile(const MeshData& mesh, float Vec3::* across, float line, float Vec3::* along) {
            Vector<EdgePoint> points;
            for (const Vertex3D& vertex : mesh.vertices) {
                if (vertex.position.*across != line) {
                    continue;
                }
                const float at = vertex.position.*along;
                const float height = vertex.position.y;
                const auto found = std::find_if(points.begin(), points.end(), [at](const EdgePoint& point) { return point.along == at; });
                if (found == points.end()) {
                    points.push_back({at, height, height});
                } else {
                    found->top = std::max(found->top, height);
                    found->bottom = std::min(found->bottom, height);
                }
            }
            std::sort(points.begin(), points.end(), [](const EdgePoint& a, const EdgePoint& b) { return a.along < b.along; });
            return points;
        }

        EdgePoint EdgeAt(const Vector<EdgePoint>& points, float along) {
            for (size_t i = 1; i < points.size(); ++i) {
                if (along <= points[i].along) {
                    const EdgePoint& from = points[i - 1];
                    const EdgePoint& to = points[i];
                    const float t = (along - from.along) / (to.along - from.along);
                    return {along, std::lerp(from.top, to.top, t), std::lerp(from.bottom, to.bottom, t)};
                }
            }
            return Back(points);
        }

        /// At every sample of the shared edge the skirt under the higher ground reaches the lower one
        void ExpectNoGap(const MeshData& first, const MeshData& second, float Vec3::* across, float line, float Vec3::* along) {
            const Vector<EdgePoint> firstEdge = EdgeProfile(first, across, line, along);
            const Vector<EdgePoint> secondEdge = EdgeProfile(second, across, line, along);
            ASSERT_GE(firstEdge.size(), 2u);
            ASSERT_GE(secondEdge.size(), 2u);
            const float from = firstEdge.front().along;
            const float step = (firstEdge.back().along - from) / static_cast<float>(kChunkCells);
            for (uint32_t i = 0; i <= kChunkCells; ++i) {
                const float at = i == kChunkCells ? firstEdge.back().along : from + static_cast<float>(i) * step;
                const EdgePoint a = EdgeAt(firstEdge, at);
                const EdgePoint b = EdgeAt(secondEdge, at);
                const EdgePoint& higher = a.top > b.top ? a : b;
                const EdgePoint& lower = a.top > b.top ? b : a;
                EXPECT_LE(higher.bottom, lower.top + kTolerance) << "at " << at;
            }
        }

        /// ExpectNoGap() of every two neighbouring chunks of @p field at every two levels
        void ExpectNoGapsAtAnyLevels(const HeightField& field) {
            const TerrainChunkGrid grid = MakeTerrainChunkGrid(field, kChunkCells);
            for (uint32_t firstLevel = 0; firstLevel <= grid.maxLevel; ++firstLevel) {
                for (uint32_t secondLevel = 0; secondLevel <= grid.maxLevel; ++secondLevel) {
                    SCOPED_TRACE(testing::Message() << "levels " << firstLevel << " and " << secondLevel);
                    for (uint32_t i = 0; i < grid.count; ++i) {
                        for (uint32_t j = 0; j + 1 < grid.count; ++j) {
                            // Along X the neighbours share a line of constant x, along Z one of constant z
                            const float x = field.Position((j + 1) * grid.cells, 0).x;
                            ExpectNoGap(MakeTerrainChunk(field, grid, j, i, firstLevel), MakeTerrainChunk(field, grid, j + 1, i, secondLevel), &Vec3::x, x, &Vec3::z);
                            const float z = field.Position(0, (j + 1) * grid.cells).z;
                            ExpectNoGap(MakeTerrainChunk(field, grid, i, j, firstLevel), MakeTerrainChunk(field, grid, i, j + 1, secondLevel), &Vec3::z, z, &Vec3::x);
                        }
                    }
                }
            }
        }

    }  // namespace

    TEST(TerrainGeometryTest, ChunkCellsArePowersOfTwoWithinTheTile) {
        const HeightField field = MakeHills();

        EXPECT_EQ(MakeTerrainChunkGrid(field, 16).count, 4u);
        EXPECT_EQ(MakeTerrainChunkGrid(field, 31).cells, 16u);
        EXPECT_EQ(MakeTerrainChunkGrid(field, 1000).cells, kSide - 1);
        EXPECT_EQ(MakeTerrainChunkGrid(field, 0).cells, kMinTerrainChunkCells);
        const HeightField small = Require(HeightField::FromSamples(Vector<float>(9, 0.0f), 3, {2.0f, 2.0f}));
        EXPECT_EQ(MakeTerrainChunkGrid(small, 64).cells, 2u);
        EXPECT_EQ(MakeTerrainChunkGrid(HeightField{}, 64).count, 0u);
    }

    TEST(TerrainGeometryTest, GroundFacesUpAndSkirtsFaceOutOfTheirChunk) {
        const HeightField field = MakeHills();
        const TerrainChunkGrid grid = MakeTerrainChunkGrid(field, kChunkCells);

        for (uint32_t level = 0; level <= grid.maxLevel; ++level) {
            const MeshData mesh = MakeTerrainChunk(field, grid, 1, 2, level);
            const Aabb bounds = TerrainChunkBounds(field, grid, 1, 2);
            const Vec3 middle = CenterExtentsOf(bounds).center;
            size_t ground = 0;
            size_t skirt = 0;
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const Vec3 a = At(mesh.vertices, mesh.indices[i]).position;
                const Vec3 b = At(mesh.vertices, mesh.indices[i + 1]).position;
                const Vec3 c = At(mesh.vertices, mesh.indices[i + 2]).position;
                const Vec3 facing = Cross(b - a, c - a);
                if (facing.y != 0.0f) {
                    ++ground;
                    EXPECT_GT(facing.y, 0.0f) << "level " << level << ", triangle " << i / 3;
                } else {
                    ++skirt;
                    const Vec3 outwards = (a + b + c) / 3.0f - middle;
                    EXPECT_GT(facing.x * outwards.x + facing.z * outwards.z, 0.0f) << "level " << level << ", triangle " << i / 3;
                }
            }
            const size_t quads = kChunkCells >> level;
            EXPECT_EQ(ground, 2 * quads * quads);
            EXPECT_EQ(skirt, 4 * 2 * quads);
        }
    }

    TEST(TerrainGeometryTest, TextureCoordinatesRunOverTheWholeTile) {
        const HeightField field = MakeHills();
        const TerrainChunkGrid grid = MakeTerrainChunkGrid(field, kChunkCells);

        const MeshData last = MakeTerrainChunk(field, grid, grid.count - 1, grid.count - 1, 0);

        const Vertex3D& corner = At(last.vertices, size_t{kChunkCells + 1} * (kChunkCells + 1) - 1);
        EXPECT_EQ(corner.uv, Vec2(1.0f, 1.0f));
        EXPECT_EQ(corner.position, field.Position(kSide - 1, kSide - 1));
        EXPECT_EQ(At(last.vertices, 0).uv, Vec2(0.75f, 0.75f));
    }

    TEST(TerrainGeometryTest, SkirtsCloseTheGapBetweenNeighboursOfAnyTwoLevels) {
        const HeightField hills = MakeHills();
        // A deep bed along the line that two columns of chunks share, which lowers the coarse vertices on it and beside it
        TerrainStrip strip;
        strip.points = {{0.0f, -15.0f, -40.0f}, {4.0f, -15.0f, 40.0f}};
        const HeightField carved = CarveTerrainStrips(hills, {&strip, 1});

        for (const HeightField* field : {&hills, &carved}) {
            SCOPED_TRACE(field == &hills ? "the hills" : "a bed cut into them");
            ASSERT_NO_FATAL_FAILURE(ExpectNoGapsAtAnyLevels(*field));
        }
    }

    TEST(TerrainGeometryTest, LevelGoesUpByOneForEachDoublingOfTheDistanceToTheBox) {
        const Aabb box{{0.0f, 0.0f, 0.0f}, {10.0f, 2.0f, 10.0f}};
        const auto at = [&box](float beyond) { return SelectTerrainLevel(box, {10.0f + beyond, 1.0f, 5.0f}, 20.0f, 3); };

        EXPECT_EQ(SelectTerrainLevel(box, {5.0f, 1.0f, 5.0f}, 20.0f, 3), 0u);
        EXPECT_EQ(at(19.0f), 0u);
        EXPECT_EQ(at(21.0f), 1u);
        EXPECT_EQ(at(41.0f), 2u);
        EXPECT_EQ(at(81.0f), 3u);
        EXPECT_EQ(at(10000.0f), 3u);
        // The distance is to the box, above it too
        EXPECT_EQ(SelectTerrainLevel(box, {5.0f, 43.0f, 5.0f}, 20.0f, 3), 2u);
        EXPECT_EQ(SelectTerrainLevel(box, {10000.0f, 0.0f, 0.0f}, 0.0f, 3), 0u);
    }

}  // namespace BECore::Tests
