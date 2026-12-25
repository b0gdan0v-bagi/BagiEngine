#include "TerrainField.h"

#include <Stress/StressRandom.h>
#include <cmath>

namespace BECore::Stress {

    namespace {

        constexpr uint64_t kSaltHills = 11;
        constexpr uint64_t kSaltBumps = 12;
        /// Metres between the points of the two noises the land is the sum of, and the share of the height of the broad one
        constexpr float kHillSpacing = 24.0f;
        constexpr float kBumpSpacing = 7.0f;
        constexpr float kHillShare = 0.75f;

        constexpr uint32_t kRoadSegments = 8;
        constexpr float kRoadSwing = 4.0f;
        constexpr float kRoadWaveMetres = 14.0f;
        constexpr float kRoadWidth = 4.0f;
        constexpr float kRoadDepth = 0.5f;
        constexpr float kRoadShoulder = 2.0f;

        /// The value of the lattice point (@p column, @p row) in [0, 1)
        float Lattice(int32_t column, int32_t row, uint64_t salt) {
            constexpr uint32_t kRowBits = 16;
            constexpr uint32_t kRowMask = 0xFFFF;
            return Unit((static_cast<uint32_t>(column) << kRowBits) | (static_cast<uint32_t>(row) & kRowMask), salt);
        }

        /// A smooth noise in [0, 1) with one lattice point every @p spacing metres
        float Noise(float x, float z, float spacing, uint64_t salt) {
            const float alongX = x / spacing;
            const float alongZ = z / spacing;
            const float column = std::floor(alongX);
            const float row = std::floor(alongZ);
            const float shareX = (alongX - column) * (alongX - column) * (3.0f - 2.0f * (alongX - column));
            const float shareZ = (alongZ - row) * (alongZ - row) * (3.0f - 2.0f * (alongZ - row));
            const int32_t left = static_cast<int32_t>(column);
            const int32_t top = static_cast<int32_t>(row);
            const float near = Between(Lattice(left, top, salt), Lattice(left + 1, top, salt), shareX);
            const float far = Between(Lattice(left, top + 1, salt), Lattice(left + 1, top + 1, salt), shareX);
            return Between(near, far, shareZ);
        }

    }  // namespace

    Vec3 PlaceTerrainTile(uint32_t index) {
        // The indices of shell k, k * k to (k + 1) * (k + 1) - 1, are the cells that make a k x k square one wider and one deeper
        const uint32_t shell = static_cast<uint32_t>(std::sqrt(static_cast<double>(index)));
        const uint32_t rest = index - shell * shell;
        const uint32_t column = rest < shell ? shell : rest - shell;
        const uint32_t row = rest < shell ? rest : shell;
        const float fromMiddle = (static_cast<float>(column / 2) + 0.5f) * kTerrainTileSize;
        return {column % 2 == 0 ? fromMiddle : -fromMiddle, 0.0f, -static_cast<float>(row) * kTerrainTileSize};
    }

    float TerrainLandHeight(float x, float z) {
        return kTerrainMaxHeight * (kHillShare * Noise(x, z, kHillSpacing, kSaltHills) + (1.0f - kHillShare) * Noise(x, z, kBumpSpacing, kSaltBumps));
    }

    Vector<float> MakeTerrainHeights(const Vec3& middle) {
        constexpr float kSpacing = kTerrainTileSize / static_cast<float>(kTerrainTileSide - 1);
        Vector<float> samples;
        samples.reserve(size_t{kTerrainTileSide} * kTerrainTileSide);
        for (uint32_t row = 0; row < kTerrainTileSide; ++row) {
            const float z = middle.z - 0.5f * kTerrainTileSize + static_cast<float>(row) * kSpacing;
            for (uint32_t column = 0; column < kTerrainTileSide; ++column) {
                samples.push_back(TerrainLandHeight(middle.x - 0.5f * kTerrainTileSize + static_cast<float>(column) * kSpacing, z));
            }
        }
        return samples;
    }

    TerrainStrip MakeTerrainRoad(const Vec3& middle) {
        TerrainStrip road;
        road.width = kRoadWidth;
        road.depth = kRoadDepth;
        road.shoulder = kRoadShoulder;
        road.points.reserve(kRoadSegments + 1);
        for (uint32_t i = 0; i <= kRoadSegments; ++i) {
            const float x = -0.5f * kTerrainTileSize + static_cast<float>(i) * (kTerrainTileSize / static_cast<float>(kRoadSegments));
            const float z = kRoadSwing * std::sin((middle.x + x) / kRoadWaveMetres);
            road.points.push_back({x, TerrainLandHeight(middle.x + x, middle.z + z), z});
        }
        return road;
    }

}  // namespace BECore::Stress
