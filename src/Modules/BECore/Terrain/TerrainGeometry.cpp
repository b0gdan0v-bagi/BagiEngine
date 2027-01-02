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

        /// The vertex of the ground at a sample, at its full-resolution height
        Vertex3D SampleVertex(const HeightField& field, uint32_t column, uint32_t row) {
            const float tileCells = static_cast<float>(field.Side() - 1);
            const Vec2 uv{static_cast<float>(column) / tileCells, static_cast<float>(row) / tileCells};
            return {field.Position(column, row), field.SampleNormal(column, row), uv};
        }

        /// How far the walls of a chunk reach past what they have to close
        float WallMargin(const HeightField& field) {
            const Vec2 spacing = field.Spacing();
            return kSkirtMargin * std::min(spacing.x, spacing.y);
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
         * Two neighbours of a tile at any levels are each within the largest deviation of the shared edge from the full-resolution line, so their gap is
         * within twice that. Both compute it from the same samples. So do two tiles whose border samples agree, except that a coarse vertex sees the
         * bed of its own tile alone: the tile that lowers one closes that part itself (AppendBorderWall). The strips' cut as a floor is for a fill
         * that only one of two tiles lists, whose skirt then reaches down to the other.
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
            return std::max(2.0f * deviation, field.CutDepth()) + WallMargin(field);
        }

        /// The vertex under @p top at height @p y, which ends a wall that takes the shadow of @p top (kWallFootNormalLength)
        Vertex3D WallFoot(const Vertex3D& top, float y) {
            Vertex3D foot = top;
            foot.position.y = y;
            foot.normal = top.normal * (kWallFootNormalLength + (top.position.y - y));
            return foot;
        }

        /// One side of a chunk's grid of vertices: from `first`, `step` apart, in the order that turns the wall under them outwards
        struct SkirtSide {
            int32_t first;
            int32_t step;
        };

        void AppendSkirt(MeshData& mesh, const SkirtSide& side, uint32_t quads, float depth) {
            const uint32_t bottom = static_cast<uint32_t>(mesh.vertices.size());
            for (uint32_t i = 0; i <= quads; ++i) {
                // A copy: the push may move the vertices
                const Vertex3D top = mesh.vertices[static_cast<size_t>(side.first + static_cast<int32_t>(i) * side.step)];
                mesh.vertices.push_back(WallFoot(top, top.position.y - depth));
            }
            for (uint32_t i = 0; i < quads; ++i) {
                const uint32_t top = static_cast<uint32_t>(side.first + static_cast<int32_t>(i) * side.step);
                const uint32_t nextTop = static_cast<uint32_t>(side.first + static_cast<int32_t>(i + 1) * side.step);
                mesh.indices.insert(mesh.indices.end(), {top, bottom + i, bottom + i + 1, top, bottom + i + 1, nextTop});
            }
        }

        /// A side of a chunk as samples along X or Z, for the wall it takes where it is the tile's border
        struct BorderSide {
            Edge edge;
            bool isTileBorder;
            bool isReversed;  ///< the wall faces into the chunk with a skirt's winding turned round
        };

        /**
         * @brief Where a bed lowered a coarse vertex of a side on the tile's border, the wall from the edge of the level up to the full-resolution line
         *
         * The neighbouring tile does not see this tile's bed, so its ground and its skirt stay up there. The wall faces into the chunk, from where the
         * gap is seen, and nowhere stands above the line, so no level rises through what lies on a strip.
         */
        void AppendBorderWall(MeshData& mesh, const HeightField& field, const BorderSide& side, uint32_t cells, uint32_t stride) {
            const Edge& edge = side.edge;
            const auto coarseAt = [&field, &edge, stride](uint32_t offset) { return VertexHeight(field, edge.column + offset * edge.stepColumn, edge.row + offset * edge.stepRow, stride); };
            bool isLowered = false;
            for (uint32_t offset = 0; offset <= cells && !isLowered; offset += stride) {
                isLowered = coarseAt(offset) < SampleAlong(field, edge, offset);
            }
            if (!isLowered) {
                return;
            }

            const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
            // Under the edge the wall is behind the ground, and reaching there leaves no pinholes between its vertices and the coarse edge
            const float margin = WallMargin(field);
            const auto append = [&mesh, &field, &edge, margin](uint32_t offset, float coarse) {
                Vertex3D top = SampleVertex(field, edge.column + offset * edge.stepColumn, edge.row + offset * edge.stepRow);
                top.position.y = std::max(top.position.y, coarse);
                mesh.vertices.push_back(top);
                mesh.vertices.push_back(WallFoot(top, coarse - margin));
            };
            float from = coarseAt(0);
            append(0, from);
            for (uint32_t start = 0; start < cells; start += stride) {
                const float to = coarseAt(start + stride);
                for (uint32_t i = 1; i <= stride; ++i) {
                    append(start + i, std::lerp(from, to, static_cast<float>(i) / static_cast<float>(stride)));
                }
                from = to;
            }
            for (uint32_t i = 0; i < cells; ++i) {
                const uint32_t top = first + 2 * i;
                const uint32_t bottom = top + 1;
                const uint32_t nextTop = top + 2;
                const uint32_t nextBottom = top + 3;
                if (side.isReversed) {
                    mesh.indices.insert(mesh.indices.end(), {top, nextBottom, bottom, top, nextTop, nextBottom});
                } else {
                    mesh.indices.insert(mesh.indices.end(), {top, bottom, nextBottom, top, nextBottom, nextTop});
                }
            }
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

    TerrainCut CutTerrain(const HeightField& field, uint32_t chunkCells) {
        TerrainCut cut{.grid = MakeTerrainChunkGrid(field, chunkCells)};
        cut.bounds.reserve(size_t{cut.grid.count} * cut.grid.count);
        for (uint32_t row = 0; row < cut.grid.count; ++row) {
            for (uint32_t column = 0; column < cut.grid.count; ++column) {
                cut.bounds.push_back(TerrainChunkBounds(field, cut.grid, column, row));
            }
        }
        return cut;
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

        mesh.vertices.reserve(size_t{width} * width + kSideCount * width);
        mesh.indices.reserve((size_t{quads} * quads + kSideCount * quads) * kIndicesPerQuad);
        for (uint32_t j = 0; j < width; ++j) {
            const uint32_t sampleRow = firstRow + j * stride;
            for (uint32_t i = 0; i < width; ++i) {
                const uint32_t sampleColumn = firstColumn + i * stride;
                Vertex3D vertex = SampleVertex(field, sampleColumn, sampleRow);
                vertex.position.y = VertexHeight(field, sampleColumn, sampleRow, stride);
                mesh.vertices.push_back(vertex);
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
        const Array<BorderSide, kSideCount> borders = {{
            {{firstColumn, firstRow, 1, 0}, row == 0, false},
            {{firstColumn, firstRow + grid.cells, 1, 0}, row + 1 == grid.count, true},
            {{firstColumn, firstRow, 0, 1}, column == 0, true},
            {{firstColumn + grid.cells, firstRow, 0, 1}, column + 1 == grid.count, false},
        }};
        for (const BorderSide& border : borders) {
            if (border.isTileBorder) {
                AppendBorderWall(mesh, field, border, grid.cells, stride);
            }
        }
        return mesh;
    }

    MeshData MakeTerrainChunk(const HeightField& field, const TerrainChunkGrid& grid, const TerrainChunkLevel& chunk) {
        return MakeTerrainChunk(field, grid, static_cast<uint32_t>(chunk.chunk % grid.count), static_cast<uint32_t>(chunk.chunk / grid.count), chunk.level);
    }

    float TerrainChunkDistance(const Aabb& bounds, const Vec3& point) {
        const Vec3 outside{std::max({bounds.min.x - point.x, 0.0f, point.x - bounds.max.x}), std::max({bounds.min.y - point.y, 0.0f, point.y - bounds.max.y}),
                           std::max({bounds.min.z - point.z, 0.0f, point.z - bounds.max.z})};
        return outside.Length();
    }

    uint32_t SelectTerrainLevel(const Aabb& bounds, const Vec3& point, float lodDistance, uint32_t maxLevel) {
        if (!(lodDistance > 0.0f)) {
            return 0;
        }
        const float distance = TerrainChunkDistance(bounds, point);
        uint32_t level = 0;
        for (float limit = lodDistance; level < maxLevel && distance >= limit; limit *= 2.0f) {
            ++level;
        }
        return level;
    }

    Vector<TerrainChunkLevel> SelectTerrainChunks(const TerrainCut& cut, const TerrainView& view) {
        Vector<TerrainChunkLevel> chunks;
        chunks.reserve(cut.bounds.size());
        for (size_t i = 0; i < cut.bounds.size(); ++i) {
            chunks.push_back({i, SelectTerrainLevel(cut.bounds[i], view.eye, view.lodDistance, cut.grid.maxLevel)});
        }
        std::sort(chunks.begin(), chunks.end(), [&cut, &view](const TerrainChunkLevel& left, const TerrainChunkLevel& right) {
            const float toLeft = TerrainChunkDistance(cut.bounds[left.chunk], view.eye);
            const float toRight = TerrainChunkDistance(cut.bounds[right.chunk], view.eye);
            return toLeft != toRight ? toLeft < toRight : left.chunk < right.chunk;
        });
        return chunks;
    }

}  // namespace BECore
