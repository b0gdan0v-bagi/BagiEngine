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

        constexpr uint32_t kBorderTileSide = 65;
        constexpr float kBorderTileSize = 64.0f;
        /// The levels of a chunk of kChunkCells
        constexpr uint32_t kLevelCount = 5;

        /**
         * @brief One of two tiles side by side over one ground, so their border samples agree
         *
         * @p across is the axis that runs over the border, which is at 0, and @p centre is where the tile's middle stands on it.
         */
        HeightField MakeBorderTile(float Vec3::* across, float centre, bool isHilly) {
            Vector<float> samples;
            samples.reserve(size_t{kBorderTileSide} * kBorderTileSide);
            for (uint32_t row = 0; row < kBorderTileSide; ++row) {
                for (uint32_t column = 0; column < kBorderTileSide; ++column) {
                    Vec3 world{static_cast<float>(column) - kBorderTileSize * 0.5f, 0.0f, static_cast<float>(row) - kBorderTileSize * 0.5f};
                    world.*across += centre;
                    const uint32_t ripple = (static_cast<uint32_t>(world.x + 2.0f * kBorderTileSize) * 7919 + static_cast<uint32_t>(world.z + 2.0f * kBorderTileSize) * 104729) % 13;
                    const float hill = 1.5f * std::sin(world.x * 0.35f) * std::cos(world.z * 0.27f) + static_cast<float>(ripple) * 0.1f;
                    samples.push_back(10.0f + (isHilly ? hill : 0.0f));
                }
            }
            return Require(HeightField::FromSamples(std::move(samples), kBorderTileSide, {kBorderTileSize, kBorderTileSize}));
        }

        /// The height of the ground of a chunk at @p at on its side that lies on @p line, from the grid's vertices and not those of the walls
        float GroundAlongBorder(const MeshData& mesh, uint32_t level, float Vec3::* across, float line, float Vec3::* along, float at) {
            const size_t width = (kChunkCells >> level) + 1;
            Vector<EdgePoint> points;
            for (size_t i = 0; i < width * width; ++i) {
                const Vec3 position = At(mesh.vertices, i).position;
                if (position.*across == line) {
                    points.push_back({position.*along, position.y, position.y});
                }
            }
            std::sort(points.begin(), points.end(), [](const EdgePoint& a, const EdgePoint& b) { return a.along < b.along; });
            return EdgeAt(points, at).top;
        }

        struct HeightSpan {
            float lowest;
            float highest;
        };

        /// Adds the heights that the walls of @p mesh on @p line cover at @p at, those only whose front looks toward @p facing along @p across
        void AddWallSpans(const MeshData& mesh, float Vec3::* across, float line, float Vec3::* along, float at, float facing, Vector<HeightSpan>& spans) {
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                Array<Vec3, 3> corners;
                for (size_t corner = 0; corner < corners.size(); ++corner) {
                    corners[corner] = At(mesh.vertices, At(mesh.indices, i + corner)).position;
                }
                const bool isOnLine = std::all_of(corners.begin(), corners.end(), [across, line](const Vec3& corner) { return corner.*across == line; });
                if (!isOnLine || Cross(corners[1] - corners[0], corners[2] - corners[0]).*across * facing <= 0.0f) {
                    continue;
                }
                float lowest = std::numeric_limits<float>::max();
                float highest = std::numeric_limits<float>::lowest();
                const auto add = [&lowest, &highest](float height) {
                    lowest = std::min(lowest, height);
                    highest = std::max(highest, height);
                };
                for (size_t corner = 0; corner < corners.size(); ++corner) {
                    const Vec3& from = corners[corner];
                    const Vec3& to = corners[(corner + 1) % corners.size()];
                    if (from.*along == at) {
                        add(from.y);
                    } else if ((from.*along - at) * (to.*along - at) < 0.0f) {
                        add(std::lerp(from.y, to.y, (at - from.*along) / (to.*along - from.*along)));
                    }
                }
                if (lowest <= highest) {
                    spans.push_back({lowest, highest});
                }
            }
        }

        /**
         * @brief Where the ground of one of two tiles stands above the other's, walls seen from the lower side cover the step
         *
         * @p first is the chunk below the border along @p across, @p second the one above it.
         */
        void ExpectStepClosed(const MeshData& first, uint32_t firstLevel, const MeshData& second, uint32_t secondLevel, float Vec3::* across, float Vec3::* along, float from) {
            constexpr float kHalfTile = kBorderTileSize * 0.5f;
            for (uint32_t i = 0; i <= 2 * kChunkCells; ++i) {
                const float at = from + static_cast<float>(i) * 0.5f;
                const float below = GroundAlongBorder(first, firstLevel, across, kHalfTile, along, at);
                const float above = GroundAlongBorder(second, secondLevel, across, -kHalfTile, along, at);
                const float facing = below < above ? -1.0f : 1.0f;
                Vector<HeightSpan> spans;
                AddWallSpans(first, across, kHalfTile, along, at, facing, spans);
                AddWallSpans(second, across, -kHalfTile, along, at, facing, spans);
                std::sort(spans.begin(), spans.end(), [](const HeightSpan& a, const HeightSpan& b) { return a.lowest < b.lowest; });
                float covered = std::min(below, above);
                for (const auto& [lowest, highest] : spans) {
                    if (lowest <= covered + kTolerance) {
                        covered = std::max(covered, highest);
                    }
                }
                EXPECT_GE(covered, std::max(below, above) - kTolerance) << "at " << at;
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

    TEST(TerrainGeometryTest, TheFootOfAWallCarriesTheWayUpToItsTopInTheLengthOfItsNormal) {
        // A road near the tile's +X border, so coarse levels carry a border wall besides the skirts
        TerrainStrip strip;
        strip.points = {{26.0f, 7.0f, -32.0f}, {26.0f, 7.0f, 32.0f}};
        const HeightField field = CarveTerrainStrips(MakeBorderTile(&Vec3::x, -32.0f, true), {&strip, 1});
        const TerrainChunkGrid grid = MakeTerrainChunkGrid(field, kChunkCells);
        size_t borderWallVertices = 0;

        for (uint32_t level = 0; level <= grid.maxLevel; ++level) {
            SCOPED_TRACE(testing::Message() << "level " << level);
            const MeshData mesh = MakeTerrainChunk(field, grid, grid.count - 1, 1, level);
            const size_t width = (kChunkCells >> level) + 1;
            borderWallVertices += mesh.vertices.size() - width * width - 4 * width;
            Vector<bool> isFoot(mesh.vertices.size(), false);
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                for (size_t corner = 0; corner < 3; ++corner) {
                    for (size_t other = 0; other < 3; ++other) {
                        const uint32_t topIndex = At(mesh.indices, i + corner);
                        const uint32_t footIndex = At(mesh.indices, i + other);
                        const Vertex3D& top = At(mesh.vertices, topIndex);
                        const Vertex3D& foot = At(mesh.vertices, footIndex);
                        if (top.position.x != foot.position.x || top.position.z != foot.position.z || !(top.position.y > foot.position.y)) {
                            continue;
                        }
                        isFoot[footIndex] = true;
                        const float length = foot.normal.Length();
                        EXPECT_NEAR(length - kWallFootNormalLength, top.position.y - foot.position.y, kTolerance) << "vertex " << footIndex;
                        EXPECT_NEAR((foot.normal / length - top.normal).Length(), 0.0f, kTolerance) << "vertex " << footIndex;
                    }
                }
            }
            size_t feet = 0;
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                if (isFoot[i]) {
                    ++feet;
                } else {
                    EXPECT_NEAR(At(mesh.vertices, i).normal.Length(), 1.0f, kTolerance) << "vertex " << i;
                }
            }
            // One under every vertex of the four sides, and of a border wall one under each of its tops
            EXPECT_EQ(feet, 4 * width + (mesh.vertices.size() - width * width - 4 * width) / 2);
        }
        EXPECT_GT(borderWallVertices, 0u);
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

    TEST(TerrainGeometryTest, SkirtsCloseTheGapBetweenTwoTilesWithARoadCutNearTheirBorder) {
        struct Case {
            float Vec3::* across;
            float Vec3::* along;
            float roadSide;  ///< -1 the road is in the first tile, 1 in the second
            float distance;  ///< of the road from the border
            bool isInBoth;
            bool isHilly;
        };
        Vector<Case> cases;
        for (const bool isAlongX : {false, true}) {
            for (const float roadSide : {-1.0f, 1.0f}) {
                for (const bool isHilly : {false, true}) {
                    float Vec3::* const across = isAlongX ? &Vec3::z : &Vec3::x;
                    float Vec3::* const along = isAlongX ? &Vec3::x : &Vec3::z;
                    cases.push_back({across, along, roadSide, 6.0f, false, isHilly});
                    cases.push_back({across, along, roadSide, 6.0f, true, isHilly});
                    // The bed lies on the border, so only a strip in both tiles keeps their samples agreeing
                    cases.push_back({across, along, roadSide, 2.0f, true, isHilly});
                }
            }
        }

        for (const Case& test : cases) {
            SCOPED_TRACE(testing::Message() << "border across " << (test.across == &Vec3::x ? "x" : "z") << ", road " << test.roadSide * test.distance
                                            << (test.isInBoth ? " in both tiles" : " in its tile") << (test.isHilly ? ", hills" : ", flat"));
            Array<Array<Vector<MeshData>, kLevelCount>, 2> meshes;
            uint32_t chunks = 0;
            for (size_t tile = 0; tile < meshes.size(); ++tile) {
                const float side = tile == 0 ? -1.0f : 1.0f;
                const float centre = side * kBorderTileSize * 0.5f;
                HeightField field = MakeBorderTile(test.across, centre, test.isHilly);
                if (test.isInBoth || side == test.roadSide) {
                    TerrainStrip strip;
                    for (const float end : {-0.5f, 0.5f}) {
                        Vec3 point{0.0f, 7.0f, 0.0f};
                        point.*test.across = test.roadSide * test.distance - centre;
                        point.*test.along = end * kBorderTileSize;
                        strip.points.push_back(point);
                    }
                    field = CarveTerrainStrips(field, {&strip, 1});
                }
                const TerrainChunkGrid grid = MakeTerrainChunkGrid(field, kChunkCells);
                ASSERT_EQ(grid.maxLevel + 1, kLevelCount);
                chunks = grid.count;
                for (uint32_t level = 0; level < kLevelCount; ++level) {
                    for (uint32_t i = 0; i < grid.count; ++i) {
                        const uint32_t border = tile == 0 ? grid.count - 1 : 0;
                        const bool isColumnBorder = test.across == &Vec3::x;
                        meshes[tile][level].push_back(MakeTerrainChunk(field, grid, isColumnBorder ? border : i, isColumnBorder ? i : border, level));
                    }
                }
            }
            for (uint32_t firstLevel = 0; firstLevel < kLevelCount; ++firstLevel) {
                for (uint32_t secondLevel = 0; secondLevel < kLevelCount; ++secondLevel) {
                    SCOPED_TRACE(testing::Message() << "levels " << firstLevel << " and " << secondLevel);
                    for (uint32_t i = 0; i < chunks; ++i) {
                        const float from = -kBorderTileSize * 0.5f + static_cast<float>(i * kChunkCells);
                        ExpectStepClosed(At(meshes[0][firstLevel], i), firstLevel, At(meshes[1][secondLevel], i), secondLevel, test.across, test.along, from);
                    }
                }
            }
            if (HasFailure()) {
                return;
            }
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
