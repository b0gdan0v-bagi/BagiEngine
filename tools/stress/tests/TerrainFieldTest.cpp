#include <BECore/Math/Vec3.h>
#include <Stress/TerrainField.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr uint32_t kTiles = 100;

        float SampleOf(const Vector<float>& heights, uint32_t column, uint32_t row) {
            return heights[size_t{row} * kTerrainTileSide + column];
        }

    }  // namespace

    /// The same index gives the same ground whatever was asked before it, so a bigger count keeps the first tiles
    TEST(TerrainFieldTest, ATileComesFromItsIndexAlone) {
        const Vec3 middle = PlaceTerrainTile(7);
        const Vector<float> heights = MakeTerrainHeights(middle);
        for (uint32_t i = 0; i < kTiles; ++i) {
            EXPECT_EQ(MakeTerrainHeights(PlaceTerrainTile(i)).size(), heights.size());
        }
        EXPECT_EQ(MakeTerrainHeights(PlaceTerrainTile(7)), heights);
        EXPECT_NE(MakeTerrainHeights(PlaceTerrainTile(8)), heights);
    }

    TEST(TerrainFieldTest, NoTwoTilesStandOnOnePlaceAndAllAreAheadOfTheCamera) {
        for (uint32_t i = 0; i < kMaxTerrainTiles; ++i) {
            const Vec3 middle = PlaceTerrainTile(i);
            ASSERT_LE(middle.z, 0.0f) << i;
            for (uint32_t j = 0; j < i; ++j) {
                const Vec3 other = PlaceTerrainTile(j);
                ASSERT_TRUE(middle.x != other.x || middle.z != other.z) << i << " " << j;
            }
        }
    }

    TEST(TerrainFieldTest, TheHeightsAreBoundedAndNeighboursAgreeAlongTheirBorder) {
        const Vec3 west = PlaceTerrainTile(1);
        const Vec3 east = PlaceTerrainTile(0);
        ASSERT_EQ(east.x - west.x, kTerrainTileSize);
        ASSERT_EQ(east.z, west.z);
        const Vector<float> fromWest = MakeTerrainHeights(west);
        const Vector<float> fromEast = MakeTerrainHeights(east);
        ASSERT_EQ(fromWest.size(), size_t{kTerrainTileSide} * kTerrainTileSide);

        for (const float height : fromWest) {
            ASSERT_GE(height, 0.0f);
            ASSERT_LE(height, kTerrainMaxHeight);
        }
        for (uint32_t row = 0; row < kTerrainTileSide; ++row) {
            EXPECT_EQ(SampleOf(fromWest, kTerrainTileSide - 1, row), SampleOf(fromEast, 0, row)) << row;
        }
    }

    TEST(TerrainFieldTest, TheRoadGoesOnIntoTheNeighbour) {
        const Vec3 west = PlaceTerrainTile(1);
        const Vec3 east = PlaceTerrainTile(0);
        const TerrainStrip fromWest = MakeTerrainRoad(west);
        const TerrainStrip fromEast = MakeTerrainRoad(east);
        ASSERT_GE(fromWest.points.size(), 2u);
        ASSERT_GE(fromEast.points.size(), 2u);

        const Vec3 end = fromWest.points.back() + west;
        const Vec3 start = fromEast.points.front() + east;
        EXPECT_EQ(end.x, start.x);
        EXPECT_EQ(end.y, start.y);
        EXPECT_EQ(end.z, start.z);
    }

}  // namespace BECore::Stress::Tests
