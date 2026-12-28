#include "TerrainShaping.h"

#include <BECore/Random/SplitMix64.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Utils/ByteStream.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr size_t kBytesPerSample = 2;

        bool IsRadius(float value) {
            return value > 0.0f && IsTerrainWidth(value);
        }

        Optional<String> FindFault(const TerrainShape& shape) {
            const auto fault = [](bool isSound, StringView rule) { return isSound ? Optional<String>() : Optional<String>(String(rule)); };
            return std::visit(
                Overload{
                    [&](const TerrainLevel& level) { return fault(IsTerrainCoordinate(level.height), "level: the height must be finite"); },
                    [&](const TerrainNoise& noise) {
                        return fault(IsTerrainWidth(noise.amplitude) && noise.wavelength >= kMinTerrainWavelength && noise.wavelength <= kMaxTerrainExtent && IsTerrainCoordinate(noise.offsetX) &&
                                         IsTerrainCoordinate(noise.offsetZ),
                                     Format("noise: the amplitude must not be negative, the wavelength at least {} m and the offsets finite", kMinTerrainWavelength));
                    },
                    [&](const TerrainHill& hill) {
                        return fault(IsTerrainCoordinate(hill.x) && IsTerrainCoordinate(hill.z) && IsRadius(hill.radius) && IsTerrainCoordinate(hill.height),
                                     "hill: the radius must be above 0 and the rest finite");
                    },
                    [&](const TerrainFlat& flat) {
                        return fault(IsTerrainCoordinate(flat.x) && IsTerrainCoordinate(flat.z) && IsRadius(flat.radius) && IsTerrainWidth(flat.blend) && IsTerrainCoordinate(flat.height),
                                     "flat: the radius must be above 0, the blend not negative and the rest finite");
                    },
                    [&](const TerrainStrip& road) {
                        const bool arePointsSound = std::all_of(road.points.begin(), road.points.end(),
                                                                [](const Vec3& point) { return IsTerrainCoordinate(point.x) && IsTerrainCoordinate(point.y) && IsTerrainCoordinate(point.z); });
                        return fault(road.points.size() >= 2 && arePointsSound && IsTerrainWidth(road.width) && IsTerrainCoordinate(road.depth) && IsTerrainWidth(road.shoulder),
                                     "road: it needs at least two finite points, a width and a shoulder that are not negative and a finite depth");
                    },
                },
                shape);
        }

        /// The number at a corner of the noise's lattice, 0 to 1
        float LatticeValue(uint32_t seed, int64_t column, int64_t row) {
            const uint64_t ofSeed = SplitMix64Finalize(uint64_t{seed} + kSplitMix64Step);
            const uint64_t ofColumn = SplitMix64Finalize(ofSeed + static_cast<uint64_t>(column));
            const uint64_t hash = SplitMix64Finalize(ofColumn + static_cast<uint64_t>(row));
            // The top 24 bits, every value of which a float holds
            return static_cast<float>(hash >> 40) * 0x1p-24f;
        }

        float NoiseAt(const TerrainNoise& noise, float x, float z) {
            // In double, so that two tiles that reach one point of the world by different offsets read one place of the lattice
            const double along = (double{x} + double{noise.offsetX}) / double{noise.wavelength};
            const double across = (double{z} + double{noise.offsetZ}) / double{noise.wavelength};
            const double column = std::floor(along);
            const double row = std::floor(across);
            const float shareX = TerrainSmoothStep(static_cast<float>(along - column));
            const float shareZ = TerrainSmoothStep(static_cast<float>(across - row));
            const int64_t left = static_cast<int64_t>(column);
            const int64_t back = static_cast<int64_t>(row);
            const float near = std::lerp(LatticeValue(noise.seed, left, back), LatticeValue(noise.seed, left + 1, back), shareX);
            const float far = std::lerp(LatticeValue(noise.seed, left, back + 1), LatticeValue(noise.seed, left + 1, back + 1), shareX);
            return noise.amplitude * (std::lerp(near, far, shareZ) * 2.0f - 1.0f);
        }

        /// Sets each height to what @p change makes of the place of its sample on @p grid and of the height it has
        template <typename TChange>
        void ChangeHeights(const HeightField& grid, Vector<float>& heights, TChange change) {
            size_t at = 0;
            for (uint32_t row = 0; row < grid.Side(); ++row) {
                for (uint32_t column = 0; column < grid.Side(); ++column, ++at) {
                    const Vec3 place = grid.Position(column, row);
                    heights[at] = change(place.x, place.z, heights[at]);
                }
            }
        }

        void Apply(const TerrainShape& shape, const HeightField& grid, Vector<float>& heights) {
            std::visit(Overload{
                           [&](const TerrainLevel& level) { std::fill(heights.begin(), heights.end(), level.height); },
                           [&](const TerrainNoise& noise) { ChangeHeights(grid, heights, [&noise](float x, float z, float height) { return height + NoiseAt(noise, x, z); }); },
                           [&](const TerrainHill& hill) {
                               ChangeHeights(grid, heights, [&hill](float x, float z, float height) {
                                   const float share = std::hypot(x - hill.x, z - hill.z) / hill.radius;
                                   const float bell = 1.0f - share * share;
                                   return share < 1.0f ? height + hill.height * bell * bell : height;
                               });
                           },
                           [&](const TerrainFlat& flat) {
                               ChangeHeights(grid, heights, [&flat](float x, float z, float height) {
                                   return std::lerp(height, flat.height, TerrainFade(std::hypot(x - flat.x, z - flat.z), flat.radius, flat.blend));
                               });
                           },
                           [&](const TerrainStrip& road) {
                               const HeightField carved = CarveTerrainStrips(grid.Reshaped(heights, {}, 0.0f), {&road, 1});
                               heights.assign(carved.Samples().begin(), carved.Samples().end());
                           },
                       },
                       shape);
        }

    }  // namespace

    std::expected<uint32_t, String> FindR16Side(Span<const uint8_t> bytes) {
        const std::expected<HeightField, String> field = HeightField::FromR16(bytes, {1.0f, 1.0f}, 0.0f, 1.0f);
        if (!field) {
            return std::unexpected(field.error());
        }
        return field->Side();
    }

    std::expected<Vector<uint8_t>, String> MakeFlatR16(uint32_t side) {
        if (!IsHeightFieldSide(side)) {
            return std::unexpected(Format("{} is not a side of 2^m + 1 samples from {} to {}", side, kMinHeightFieldSide, kMaxHeightFieldSide));
        }
        return Vector<uint8_t>(size_t{side} * side * kBytesPerSample, uint8_t{0});
    }

    std::expected<ShapedTerrain, String> ShapeTerrain(Span<const uint8_t> bytes, const Vec2& size, float minHeight, float maxHeight, Span<const TerrainShape> shapes) {
        if (!(IsTerrainCoordinate(minHeight) && IsTerrainCoordinate(maxHeight) && maxHeight > minHeight)) {
            return std::unexpected(Format("the heights from {} to {} are not a range: the highest must be above the lowest", minHeight, maxHeight));
        }
        // Bounded, so that a place on the tile stays within what the noise's lattice can index
        if (size.x > kMaxTerrainExtent || size.y > kMaxTerrainExtent) {
            return std::unexpected(Format("a tile of {} x {} metres is larger than {} m a side", size.x, size.y, kMaxTerrainExtent));
        }
        const std::expected<HeightField, String> grid = HeightField::FromR16(bytes, size, minHeight, maxHeight);
        if (!grid) {
            return std::unexpected(grid.error());
        }
        for (size_t i = 0; i < shapes.size(); ++i) {
            if (const Optional<String> fault = FindFault(shapes[i])) {
                return std::unexpected(Format("operation {}, {}", i, *fault));
            }
        }

        const Span<const float> original = grid->Samples();
        Vector<float> heights(original.begin(), original.end());
        for (const TerrainShape& shape : shapes) {
            Apply(shape, *grid, heights);
        }

        ShapedTerrain result;
        result.bytes.assign(bytes.begin(), bytes.end());
        result.side = grid->Side();
        const double range = double{maxHeight} - double{minHeight};
        uint32_t lowest = std::numeric_limits<uint16_t>::max();
        uint32_t highest = 0;
        for (size_t i = 0; i < heights.size(); ++i) {
            uint8_t* const sample = result.bytes.data() + i * kBytesPerSample;
            uint32_t raw = LoadU16(sample);
            // An untouched sample keeps its bytes: the way to metres and back need not return them in a range far from 0
            if (heights[i] != original[i]) {
                if (heights[i] < minHeight || heights[i] > maxHeight) {
                    ++result.clipped;
                }
                const double share = (double{std::clamp(heights[i], minHeight, maxHeight)} - double{minHeight}) / range;
                raw = static_cast<uint32_t>(std::lround(share * double{kMaxRawHeightSample}));
                sample[0] = static_cast<uint8_t>(raw & 0xFF);
                sample[1] = static_cast<uint8_t>(raw >> 8);
            }
            lowest = std::min(lowest, raw);
            highest = std::max(highest, raw);
        }
        result.lowest = minHeight + static_cast<float>(lowest) / kMaxRawHeightSample * (maxHeight - minHeight);
        result.highest = minHeight + static_cast<float>(highest) / kMaxRawHeightSample * (maxHeight - minHeight);
        return result;
    }

}  // namespace BECore
