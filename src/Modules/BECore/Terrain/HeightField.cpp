#include "HeightField.h"

#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kMaxRawSample = 65535.0f;
        constexpr size_t kBytesPerSample = 2;

        /// In cells: a world position brought into the space of a tile may miss the shared edge of two tiles by its rounding
        constexpr float kEdgeTolerance = 0.001f;

        bool IsSide(uint32_t side) {
            return side >= kMinHeightFieldSide && side <= kMaxHeightFieldSide && std::has_single_bit(side - 1);
        }

        bool IsTileSize(const Vec2& size) {
            return size.IsFinite() && size.x > 0.0f && size.y > 0.0f;
        }

    }  // namespace

    std::expected<HeightField, String> HeightField::FromR16(Span<const uint8_t> bytes, const Vec2& size, float minHeight, float maxHeight) {
        const size_t count = bytes.size() / kBytesPerSample;
        const uint32_t side = static_cast<uint32_t>(std::sqrt(static_cast<double>(count)));
        if (bytes.size() % kBytesPerSample != 0 || size_t{side} * side != count || !IsSide(side)) {
            return std::unexpected(Format("{} bytes are not n x n 16-bit samples with n = 2^m + 1 from {} to {}", bytes.size(), kMinHeightFieldSide, kMaxHeightFieldSide));
        }
        if (!std::isfinite(minHeight) || !std::isfinite(maxHeight) || maxHeight < minHeight) {
            return std::unexpected(Format("the heights from {} to {} are not a range", minHeight, maxHeight));
        }

        const float range = maxHeight - minHeight;
        Vector<float> samples(count);
        for (size_t i = 0; i < count; ++i) {
            const uint32_t raw = uint32_t{bytes[i * kBytesPerSample]} | (uint32_t{bytes[i * kBytesPerSample + 1]} << 8);
            samples[i] = minHeight + static_cast<float>(raw) / kMaxRawSample * range;
        }
        return FromSamples(std::move(samples), side, size);
    }

    std::expected<HeightField, String> HeightField::FromSamples(Vector<float> samples, uint32_t side, const Vec2& size) {
        if (!IsSide(side) || samples.size() != size_t{side} * side) {
            return std::unexpected(Format("{} samples are not {} x {} with a side of 2^m + 1 from {} to {}", samples.size(), side, side, kMinHeightFieldSide, kMaxHeightFieldSide));
        }
        if (!IsTileSize(size)) {
            return std::unexpected(Format("a tile of {} x {} metres has no area", size.x, size.y));
        }
        if (!std::all_of(samples.begin(), samples.end(), [](float height) { return std::isfinite(height); })) {
            return std::unexpected(String("a height is not a finite number"));
        }

        HeightField field;
        field._samples = std::move(samples);
        field._side = side;
        field._size = size;
        return field;
    }

    HeightField HeightField::Reshaped(Vector<float> samples, Vector<uint8_t> bed, float cutDepth) const {
        ASSERT(samples.size() == _samples.size() && (bed.empty() || bed.size() == _samples.size()));
        HeightField field = *this;
        field._samples = std::move(samples);
        field._bed = std::move(bed);
        field._cutDepth = cutDepth;
        return field;
    }

    Vec2 HeightField::Spacing() const {
        if (IsEmpty()) {
            return {};
        }
        const float cells = static_cast<float>(_side - 1);
        return {_size.x / cells, _size.y / cells};
    }

    Vec3 HeightField::Position(uint32_t column, uint32_t row) const {
        const Vec2 spacing = Spacing();
        return {static_cast<float>(column) * spacing.x - _size.x * 0.5f, Sample(column, row), static_cast<float>(row) * spacing.y - _size.y * 0.5f};
    }

    Vec3 HeightField::SampleNormal(uint32_t column, uint32_t row) const {
        const uint32_t last = _side - 1;
        const uint32_t left = column > 0 ? column - 1 : column;
        const uint32_t right = column < last ? column + 1 : column;
        const uint32_t back = row > 0 ? row - 1 : row;
        const uint32_t front = row < last ? row + 1 : row;
        const Vec2 spacing = Spacing();
        const float slopeX = (Sample(right, row) - Sample(left, row)) / (static_cast<float>(right - left) * spacing.x);
        const float slopeZ = (Sample(column, front) - Sample(column, back)) / (static_cast<float>(front - back) * spacing.y);
        return Vec3{-slopeX, 1.0f, -slopeZ}.Normalized();
    }

    Optional<HeightField::Cell> HeightField::FindCell(float x, float z) const {
        if (IsEmpty()) {
            return std::nullopt;
        }
        const Vec2 spacing = Spacing();
        const float last = static_cast<float>(_side - 1);
        const float column = (x + _size.x * 0.5f) / spacing.x;
        const float row = (z + _size.y * 0.5f) / spacing.y;
        // Negated, so a NaN is outside
        if (!(column >= -kEdgeTolerance && column <= last + kEdgeTolerance && row >= -kEdgeTolerance && row <= last + kEdgeTolerance)) {
            return std::nullopt;
        }

        const float onColumn = std::clamp(column, 0.0f, last);
        const float onRow = std::clamp(row, 0.0f, last);
        // The far edge belongs to the last cell
        const uint32_t cellColumn = std::min(static_cast<uint32_t>(onColumn), _side - 2);
        const uint32_t cellRow = std::min(static_cast<uint32_t>(onRow), _side - 2);
        return Cell{cellColumn, cellRow, onColumn - static_cast<float>(cellColumn), onRow - static_cast<float>(cellRow)};
    }

    Optional<float> HeightField::HeightAt(float x, float z) const {
        const Optional<Cell> cell = FindCell(x, z);
        if (!cell) {
            return std::nullopt;
        }
        const float near = Sample(cell->column, cell->row);
        const float far = Sample(cell->column + 1, cell->row + 1);
        if (cell->alongZ >= cell->alongX) {
            const float corner = Sample(cell->column, cell->row + 1);
            return near + cell->alongZ * (corner - near) + cell->alongX * (far - corner);
        }
        const float corner = Sample(cell->column + 1, cell->row);
        return near + cell->alongX * (corner - near) + cell->alongZ * (far - corner);
    }

    Optional<Vec3> HeightField::NormalAt(float x, float z) const {
        const Optional<Cell> cell = FindCell(x, z);
        if (!cell) {
            return std::nullopt;
        }
        const float near = Sample(cell->column, cell->row);
        const float far = Sample(cell->column + 1, cell->row + 1);
        const Vec2 spacing = Spacing();
        float riseX = 0.0f;
        float riseZ = 0.0f;
        if (cell->alongZ >= cell->alongX) {
            const float corner = Sample(cell->column, cell->row + 1);
            riseX = far - corner;
            riseZ = corner - near;
        } else {
            const float corner = Sample(cell->column + 1, cell->row);
            riseX = corner - near;
            riseZ = far - corner;
        }
        return Vec3{-riseX / spacing.x, 1.0f, -riseZ / spacing.y}.Normalized();
    }

}  // namespace BECore
