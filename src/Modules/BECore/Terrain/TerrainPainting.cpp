#include "TerrainPainting.h"

#include <BECore/Math/Angles.h>
#include <BECore/Terrain/TerrainMath.h>
#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        constexpr size_t kChannels = 4;
        constexpr float kFullWeight = 255.0f;
        constexpr float kMaxSlopeDegrees = 90.0f;

        bool IsSlope(float value) {
            return value >= 0.0f && value <= kMaxSlopeDegrees;
        }

        Optional<String> FindFault(const TerrainPaintRule& rule) {
            const auto fault = [](bool isSound, StringView text) { return isSound ? Optional<String>() : Optional<String>(String(text)); };
            if (rule.layer >= kTerrainLayers) {
                return String("the layer must be from 0 to 3");
            }
            return std::visit(
                Overload{
                    [&](const TerrainFill&) { return Optional<String>(); },
                    [&](const TerrainSlopeBand& slope) {
                        return fault(IsSlope(slope.from) && IsSlope(slope.to) && slope.from != slope.to, "slope: from and to are two different angles from 0 to 90");
                    },
                    [&](const TerrainHeightBand& height) {
                        return fault(IsTerrainCoordinate(height.from) && IsTerrainCoordinate(height.to) && height.from != height.to, "height: from and to are two different finite heights");
                    },
                    [&](const TerrainCircle& circle) {
                        return fault(IsTerrainCoordinate(circle.x) && IsTerrainCoordinate(circle.z) && circle.radius > 0.0f && IsTerrainWidth(circle.radius) && IsTerrainWidth(circle.blend),
                                     "circle: the radius must be above 0, the blend not negative and the middle finite");
                    },
                    [&](const TerrainRoadBand& road) {
                        const bool arePointsSound = std::all_of(road.points.begin(), road.points.end(), [](const Vec3& point) { return IsTerrainCoordinate(point.x) && IsTerrainCoordinate(point.z); });
                        return fault(road.points.size() >= 2 && arePointsSound && IsTerrainWidth(road.width) && IsTerrainWidth(road.blend),
                                     "road: it needs at least two finite points and a width and a blend that are not negative");
                    },
                },
                rule.where);
        }

        float DistanceToLine(const Vector<Vec3>& points, float x, float z) {
            float nearest = std::numeric_limits<float>::max();
            for (size_t i = 0; i + 1 < points.size(); ++i) {
                const float alongX = points[i + 1].x - points[i].x;
                const float alongZ = points[i + 1].z - points[i].z;
                const float lengthSquared = alongX * alongX + alongZ * alongZ;
                const float share = lengthSquared > 0.0f ? std::clamp(((x - points[i].x) * alongX + (z - points[i].z) * alongZ) / lengthSquared, 0.0f, 1.0f) : 0.0f;
                nearest = std::min(nearest, std::hypot(x - points[i].x - share * alongX, z - points[i].z - share * alongZ));
            }
            return nearest;
        }

        /// The slope at each sample of @p field, in degrees from level
        Vector<float> MeasureSlopes(const HeightField& field) {
            Vector<float> slopes;
            slopes.reserve(field.Samples().size());
            for (uint32_t row = 0; row < field.Side(); ++row) {
                for (uint32_t column = 0; column < field.Side(); ++column) {
                    slopes.push_back(std::acos(std::clamp(field.SampleNormal(column, row).y, -1.0f, 1.0f)) / kDegreesToRadians);
                }
            }
            return slopes;
        }

        /// Between the four samples around the place @p alongX and @p alongZ, 0 to 1 across the tile
        float SlopeAt(const Vector<float>& slopes, uint32_t side, float alongX, float alongZ) {
            const float column = alongX * static_cast<float>(side - 1);
            const float row = alongZ * static_cast<float>(side - 1);
            const uint32_t left = std::min(static_cast<uint32_t>(column), side - 2);
            const uint32_t back = std::min(static_cast<uint32_t>(row), side - 2);
            const size_t at = size_t{back} * side + left;
            const float near = std::lerp(slopes[at], slopes[at + 1], column - static_cast<float>(left));
            const float far = std::lerp(slopes[at + side], slopes[at + side + 1], column - static_cast<float>(left));
            return std::lerp(near, far, row - static_cast<float>(back));
        }

        float Ramp(float value, float from, float to) {
            return TerrainSmoothStep((value - from) / (to - from));
        }

    }  // namespace

    std::expected<PaintedTerrain, String> PaintTerrain(const HeightField& field, uint32_t side, Span<const TerrainPaintRule> rules) {
        if (side < kMinWeightMapSide || side > kMaxWeightMapSide || !std::has_single_bit(side)) {
            return std::unexpected(Format("a weight map of {} pixels a side is not a power of two from {} to {}", side, kMinWeightMapSide, kMaxWeightMapSide));
        }
        if (field.IsEmpty()) {
            return std::unexpected(String("there is no ground to paint"));
        }
        bool readsSlope = false;
        for (size_t i = 0; i < rules.size(); ++i) {
            if (const Optional<String> fault = FindFault(rules[i])) {
                return std::unexpected(Format("rule {}, {}", i, *fault));
            }
            readsSlope = readsSlope || std::holds_alternative<TerrainSlopeBand>(rules[i].where);
        }
        const Vector<float> slopes = readsSlope ? MeasureSlopes(field) : Vector<float>();

        PaintedTerrain result;
        result.pixels.resize(size_t{side} * side * kChannels);
        Array<double, kTerrainLayers> totals{};
        uint8_t* pixel = result.pixels.data();
        for (uint32_t row = 0; row < side; ++row) {
            const float alongZ = (static_cast<float>(row) + 0.5f) / static_cast<float>(side);
            const float z = (alongZ - 0.5f) * field.Size().y;
            for (uint32_t column = 0; column < side; ++column, pixel += kChannels) {
                const float alongX = (static_cast<float>(column) + 0.5f) / static_cast<float>(side);
                const float x = (alongX - 0.5f) * field.Size().x;
                const float height = field.HeightAt(x, z).value_or(0.0f);
                const float slope = readsSlope ? SlopeAt(slopes, field.Side(), alongX, alongZ) : 0.0f;

                Array<float, kTerrainLayers> weights{1.0f};
                for (const TerrainPaintRule& rule : rules) {
                    const float cover = std::visit(Overload{
                                                       [](const TerrainFill&) { return 1.0f; },
                                                       [&](const TerrainSlopeBand& band) { return Ramp(slope, band.from, band.to); },
                                                       [&](const TerrainHeightBand& band) { return Ramp(height, band.from, band.to); },
                                                       [&](const TerrainCircle& circle) { return TerrainFade(std::hypot(x - circle.x, z - circle.z), circle.radius, circle.blend); },
                                                       [&](const TerrainRoadBand& road) { return TerrainFade(DistanceToLine(road.points, x, z), road.width * 0.5f, road.blend); },
                                                   },
                                                   rule.where);
                    for (float& weight : weights) {
                        weight *= 1.0f - cover;
                    }
                    weights[rule.layer] += cover;
                }

                // Rounded as running sums, so that the three channels never add up to more than a full weight
                float sum = 0.0f;
                long written = 0;
                for (uint32_t layer = 1; layer < kTerrainLayers; ++layer) {
                    sum = std::min(sum + weights[layer], 1.0f);
                    const long upTo = std::lround(sum * kFullWeight);
                    pixel[layer - 1] = static_cast<uint8_t>(upTo - written);
                    written = upTo;
                }
                pixel[kChannels - 1] = static_cast<uint8_t>(kFullWeight);
                for (uint32_t layer = 0; layer < kTerrainLayers; ++layer) {
                    totals[layer] += weights[layer];
                }
            }
        }
        const double count = static_cast<double>(side) * static_cast<double>(side);
        for (uint32_t layer = 0; layer < kTerrainLayers; ++layer) {
            result.shares[layer] = static_cast<float>(totals[layer] / count);
        }
        return result;
    }

}  // namespace BECore
