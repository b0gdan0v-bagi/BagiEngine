#include "TerrainGeometry.h"

#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        constexpr size_t kSideCount = 4;
        constexpr size_t kIndicesPerQuad = 6;

        /// Of the sample spacing: a skirt where the two edges have equal heights still closes the pixel holes of their unequal vertices
        constexpr float kSkirtMargin = 0.05f;

        /// Samples along one edge of a chunk, from its first corner
        struct Edge {
            uint32_t column;
            uint32_t row;
            uint32_t stepColumn;
            uint32_t stepRow;
        };

        float SampleAlong(const HeightField& field, const Edge& edge, uint32_t offset) {
            return field.Sample(edge.column + offset * edge.stepColumn, edge.row + offset * edge.stepRow);
        }

        /**
         * @brief The height of a vertex at the sample in a level that takes every @p stride-th one
         *
         * A coarse vertex stands no higher than any bed sample within a stride of it. Each corner of a coarse cell is then under every bed sample of
         * the cell, so no coarse triangle rises through what lies on a strip.
         */
        float VertexHeight(const HeightField& field, uint32_t column, uint32_t row, uint32_t stride) {
            float height = field.Sample(column, row);
            if (stride == 1 || !field.HasBed()) {
                return height;
            }
            const uint32_t last = field.Side() - 1;
            for (uint32_t atRow = row - std::min(row, stride); atRow <= std::min(row + stride, last); ++atRow) {
                for (uint32_t atColumn = column - std::min(column, stride); atColumn <= std::min(column + stride, last); ++atColumn) {
                    if (field.IsBed(atColumn, atRow)) {
                        height = std::min(height, field.Sample(atColumn, atRow));
                    }
                }
            }
            return height;
        }

        /// How far the line of any level along @p edge gets from the full-resolution samples
        float EdgeDeviation(const HeightField& field, const TerrainChunkGrid& grid, const Edge& edge) {
            float largest = 0.0f;
            for (uint32_t level = 1; level <= grid.maxLevel; ++level) {
                const uint32_t stride = 1u << level;
                const auto vertexAt = [&field, &edge, stride](uint32_t offset) { return VertexHeight(field, edge.column + offset * edge.stepColumn, edge.row + offset * edge.stepRow, stride); };
                float from = vertexAt(0);
                for (uint32_t start = 0; start < grid.cells; start += stride) {
                    const float to = vertexAt(start + stride);
                    // The ends count too: a vertex in a bed's reach stands below its sample
                    for (uint32_t i = 0; i <= stride; ++i) {
                        const float onLine = from + (to - from) * (static_cast<float>(i) / static_cast<float>(stride));
                        largest = std::max(largest, std::abs(onLine - SampleAlong(field, edge, start + i)));
                    }
                    from = to;
                }
            }
            return largest;
        }

        /**
         * @brief How far down the skirts of a chunk reach
         *
         * Two neighbours at any levels are each within the largest deviation of the shared edge from the full-resolution line, so their gap is within
         * twice that. Both compute it from the same samples. Across the border of two tiles a coarse vertex sees the bed of its own side alone,
         * so no skirt is shallower than what the strips of its tile cut.
         */
        float SkirtDepth(const HeightField& field, const TerrainChunkGrid& grid, uint32_t firstColumn, uint32_t firstRow) {
            const Array<Edge, kSideCount> edges = {{
                {firstColumn, firstRow, 1, 0},
                {firstColumn, firstRow + grid.cells, 1, 0},
                {firstColumn, firstRow, 0, 1},
                {firstColumn + grid.cells, firstRow, 0, 1},
            }};
            float deviation = 0.0f;
            for (const Edge& edge : edges) {
                deviation = std::max(deviation, EdgeDeviation(field, grid, edge));
            }
            const Vec2 spacing = field.Spacing();
            return std::max(2.0f * deviation, field.CutDepth()) + kSkirtMargin * std::min(spacing.x, spacing.y);
        }

        /// One side of a chunk's grid of vertices: from `first`, `step` apart, in the order that turns the wall under them outwards
        struct SkirtSide {
            int32_t first;
            int32_t step;
        };

        void AppendSkirt(MeshData& mesh, const SkirtSide& side, uint32_t quads, float depth) {
            const uint32_t bottom = static_cast<uint32_t>(mesh.vertices.size());
            for (uint32_t i = 0; i <= quads; ++i) {
                // The normal of the surface above is kept, so a skirt is lit like the ground whose gap it closes
                Vertex3D vertex = mesh.vertices[static_cast<size_t>(side.first + static_cast<int32_t>(i) * side.step)];
                vertex.position.y -= depth;
                mesh.vertices.push_back(vertex);
            }
            for (uint32_t i = 0; i < quads; ++i) {
                const uint32_t top = static_cast<uint32_t>(side.first + static_cast<int32_t>(i) * side.step);
                const uint32_t nextTop = static_cast<uint32_t>(side.first + static_cast<int32_t>(i + 1) * side.step);
                mesh.indices.insert(mesh.indices.end(), {top, bottom + i, bottom + i + 1, top, bottom + i + 1, nextTop});
            }
        }

        float DistanceToBox(const Aabb& box, const Vec3& point) {
            const Vec3 outside{std::max({box.min.x - point.x, 0.0f, point.x - box.max.x}), std::max({box.min.y - point.y, 0.0f, point.y - box.max.y}),
                               std::max({box.min.z - point.z, 0.0f, point.z - box.max.z})};
            return outside.Length();
        }

    }  // namespace

    TerrainChunkGrid MakeTerrainChunkGrid(const HeightField& field, uint32_t chunkCells) {
        if (field.IsEmpty()) {
            return {};
        }
        const uint32_t tileCells = field.Side() - 1;
        const uint32_t cells = std::min(std::bit_floor(std::max(chunkCells, kMinTerrainChunkCells)), tileCells);
        return {cells, tileCells / cells, static_cast<uint32_t>(std::countr_zero(cells))};
    }

    Aabb TerrainChunkBounds(const HeightField& field, const TerrainChunkGrid& grid, uint32_t column, uint32_t row) {
        const uint32_t firstColumn = column * grid.cells;
        const uint32_t firstRow = row * grid.cells;
        Aabb bounds{field.Position(firstColumn, firstRow), field.Position(firstColumn + grid.cells, firstRow + grid.cells)};
        bounds.min.y = bounds.max.y = field.Sample(firstColumn, firstRow);
        for (uint32_t sampleRow = firstRow; sampleRow <= firstRow + grid.cells; ++sampleRow) {
            for (uint32_t sampleColumn = firstColumn; sampleColumn <= firstColumn + grid.cells; ++sampleColumn) {
                const float height = field.Sample(sampleColumn, sampleRow);
                bounds.min.y = std::min(bounds.min.y, height);
                bounds.max.y = std::max(bounds.max.y, height);
            }
        }
        return bounds;
    }

    MeshData MakeTerrainChunk(const HeightField& field, const TerrainChunkGrid& grid, uint32_t column, uint32_t row, uint32_t level) {
        MeshData mesh;
        if (field.IsEmpty() || column >= grid.count || row >= grid.count) {
            return mesh;
        }
        level = std::min(level, grid.maxLevel);
        const uint32_t stride = 1u << level;
        const uint32_t quads = grid.cells >> level;
        const uint32_t width = quads + 1;
        const uint32_t firstColumn = column * grid.cells;
        const uint32_t firstRow = row * grid.cells;
        const float tileCells = static_cast<float>(field.Side() - 1);

        mesh.vertices.reserve(size_t{width} * width + kSideCount * width);
        mesh.indices.reserve((size_t{quads} * quads + kSideCount * quads) * kIndicesPerQuad);
        for (uint32_t j = 0; j < width; ++j) {
            const uint32_t sampleRow = firstRow + j * stride;
            for (uint32_t i = 0; i < width; ++i) {
                const uint32_t sampleColumn = firstColumn + i * stride;
                const Vec2 uv{static_cast<float>(sampleColumn) / tileCells, static_cast<float>(sampleRow) / tileCells};
                Vec3 position = field.Position(sampleColumn, sampleRow);
                position.y = VertexHeight(field, sampleColumn, sampleRow, stride);
                mesh.vertices.push_back(Vertex3D{position, field.SampleNormal(sampleColumn, sampleRow), uv});
            }
        }
        for (uint32_t j = 0; j < quads; ++j) {
            for (uint32_t i = 0; i < quads; ++i) {
                const uint32_t near = j * width + i;
                const uint32_t far = near + width + 1;
                mesh.indices.insert(mesh.indices.end(), {near, near + width, far, near, far, near + 1});
            }
        }

        const float depth = SkirtDepth(field, grid, firstColumn, firstRow);
        const int32_t last = static_cast<int32_t>(quads);
        const int32_t line = static_cast<int32_t>(width);
        const Array<SkirtSide, kSideCount> sides = {{
            {last, -1},                   // -Z, walking toward -X
            {last * line, 1},             // +Z, toward +X
            {0, line},                    // -X, toward +Z
            {last * line + last, -line},  // +X, toward -Z
        }};
        for (const SkirtSide& side : sides) {
            AppendSkirt(mesh, side, quads, depth);
        }
        return mesh;
    }

    uint32_t SelectTerrainLevel(const Aabb& bounds, const Vec3& point, float lodDistance, uint32_t maxLevel) {
        if (!(lodDistance > 0.0f)) {
            return 0;
        }
        const float distance = DistanceToBox(bounds, point);
        uint32_t level = 0;
        for (float limit = lodDistance; level < maxLevel && distance >= limit; limit *= 2.0f) {
            ++level;
        }
        return level;
    }

}  // namespace BECore
