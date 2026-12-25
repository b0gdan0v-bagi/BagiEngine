#include "TerrainStrips.h"

#include <Generated/TerrainStrips.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// The nearest point of a strip's line to each sample: how far in X and Z, squared, and the height of the bed there
        struct NearestLine {
            Vector<float> distanceSquared;
            Vector<float> bedHeight;
        };

        /// The samples of one axis that may be within @p reach of the span @p from to @p to
        Pair<uint32_t, uint32_t> SampleRange(float from, float to, float reach, float size, float spacing, uint32_t side) {
            const float last = static_cast<float>(side - 1);
            const float first = std::clamp(std::floor((from - reach + size * 0.5f) / spacing), 0.0f, last);
            const float end = std::clamp(std::ceil((to + reach + size * 0.5f) / spacing), 0.0f, last);
            return {static_cast<uint32_t>(first), static_cast<uint32_t>(end)};
        }

        void MeasureSegment(const HeightField& field, const Vec3& from, const Vec3& to, float reach, float depth, NearestLine& nearest) {
            const Vec2 spacing = field.Spacing();
            const uint32_t side = field.Side();
            const auto [firstColumn, lastColumn] = SampleRange(std::min(from.x, to.x), std::max(from.x, to.x), reach, field.Size().x, spacing.x, side);
            const auto [firstRow, lastRow] = SampleRange(std::min(from.z, to.z), std::max(from.z, to.z), reach, field.Size().y, spacing.y, side);
            const float alongX = to.x - from.x;
            const float alongZ = to.z - from.z;
            const float lengthSquared = alongX * alongX + alongZ * alongZ;
            for (uint32_t row = firstRow; row <= lastRow; ++row) {
                for (uint32_t column = firstColumn; column <= lastColumn; ++column) {
                    const Vec3 sample = field.Position(column, row);
                    const float share = lengthSquared > 0.0f ? std::clamp(((sample.x - from.x) * alongX + (sample.z - from.z) * alongZ) / lengthSquared, 0.0f, 1.0f) : 0.0f;
                    const float offsetX = sample.x - (from.x + share * alongX);
                    const float offsetZ = sample.z - (from.z + share * alongZ);
                    const float distanceSquared = offsetX * offsetX + offsetZ * offsetZ;
                    const float bedHeight = from.y + share * (to.y - from.y) - depth;
                    const size_t at = size_t{row} * side + column;
                    // False for a NaN of a broken point, which then shapes nothing
                    if (distanceSquared < nearest.distanceSquared[at] && std::isfinite(bedHeight)) {
                        nearest.distanceSquared[at] = distanceSquared;
                        nearest.bedHeight[at] = bedHeight;
                    }
                }
            }
        }

    }  // namespace

    HeightField CarveTerrainStrips(const HeightField& source, Span<const TerrainStrip> strips) {
        if (source.IsEmpty() || strips.empty()) {
            return source;
        }
        const Span<const float> original = source.Samples();
        const size_t count = original.size();
        const Vec2 spacing = source.Spacing();
        // No triangle is wider than the diagonal of its cell
        const float margin = std::sqrt(spacing.x * spacing.x + spacing.y * spacing.y);

        Vector<float> samples(original.begin(), original.end());
        Vector<float> bedHeights(count);
        Vector<uint8_t> bed(count, 0);
        NearestLine nearest{Vector<float>(count), Vector<float>(count)};
        float cutDepth = 0.0f;
        bool hasBed = false;
        for (const TerrainStrip& strip : strips) {
            if (strip.points.size() < 2 || !std::isfinite(strip.width + strip.depth + strip.shoulder)) {
                continue;
            }
            const float bedHalf = std::max(strip.width, 0.0f) * 0.5f + margin;
            const float shoulder = std::max(strip.shoulder, 0.0f);
            const float reach = bedHalf + shoulder;
            std::fill(nearest.distanceSquared.begin(), nearest.distanceSquared.end(), std::numeric_limits<float>::max());
            for (size_t i = 0; i + 1 < strip.points.size(); ++i) {
                MeasureSegment(source, strip.points[i], strip.points[i + 1], reach, strip.depth, nearest);
            }
            for (size_t at = 0; at < count; ++at) {
                if (nearest.distanceSquared[at] == std::numeric_limits<float>::max()) {
                    continue;
                }
                const float distance = std::sqrt(nearest.distanceSquared[at]);
                if (distance <= bedHalf) {
                    bed[at] = 1;
                    bedHeights[at] = nearest.bedHeight[at];
                    hasBed = true;
                } else if (distance < reach) {
                    const float back = (distance - bedHalf) / shoulder;
                    samples[at] = std::lerp(nearest.bedHeight[at], samples[at], back);
                }
            }
            cutDepth = std::max(cutDepth, strip.depth);
        }

        for (size_t at = 0; at < count; ++at) {
            if (bed[at] != 0) {
                samples[at] = bedHeights[at];
            }
            cutDepth = std::max(cutDepth, std::abs(original[at] - samples[at]));
        }
        if (!hasBed) {
            bed.clear();
        }
        return source.Reshaped(std::move(samples), std::move(bed), cutDepth);
    }

}  // namespace BECore
