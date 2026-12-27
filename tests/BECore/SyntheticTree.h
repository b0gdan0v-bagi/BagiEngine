#pragma once

// A tree as a `.glb` in memory: a bare trunk under a block of cut-out cards

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <Common/GlbBuilder.h>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace BECore::Tests {

    /// How finely a tree is made; its indices are 16-bit, so at most 25 cards a side
    struct TreeShape {
        uint32_t segments = 16;  ///< around the trunk
        uint32_t rings = 6;      ///< along it
        uint32_t cardsPerSide = 5;

        [[nodiscard]] constexpr uint32_t TrunkTriangles() const {
            return segments * (rings - 1) * 2;
        }

        [[nodiscard]] constexpr uint32_t CrownTriangles() const {
            return cardsPerSide * cardsPerSide * cardsPerSide * 2;
        }
    };

    struct TreeGeometry {
        Vector<float> positions;
        Vector<float> normals;
        Vector<float> uvs;
        Vector<uint16_t> indices;

        uint16_t Add(float x, float y, float z, float nx, float nz) {
            const auto index = static_cast<uint16_t>(positions.size() / 3);
            for (const float value : {x, y, z}) {
                positions.push_back(value);
            }
            for (const float value : {nx, 0.0f, nz}) {
                normals.push_back(value);
            }
            uvs.push_back(x);
            uvs.push_back(y);
            return index;
        }

        void Quad(uint16_t a, uint16_t b, uint16_t c, uint16_t d) {
            for (const uint16_t index : {a, b, c, a, c, d}) {
                indices.push_back(index);
            }
        }

        /// The primitive as JSON, with the members @p extra of its attributes
        [[nodiscard]] String Primitive(GlbBuilder& builder, uint32_t material, StringView extra = {}) const {
            const uint32_t position = builder.Accessor<float>("VEC3", Span<const float>(positions.data(), positions.size()));
            const uint32_t normal = builder.Accessor<float>("VEC3", Span<const float>(normals.data(), normals.size()));
            const uint32_t uv = builder.Accessor<float>("VEC2", Span<const float>(uvs.data(), uvs.size()));
            const uint32_t index = builder.Accessor<uint16_t>("SCALAR", Span<const uint16_t>(indices.data(), indices.size()));
            return Format(R"({{"attributes":{{"POSITION":{},"NORMAL":{},"TEXCOORD_0":{}{}}},"indices":{},"material":{}}})", position, normal, uv, extra, index, material);
        }
    };

    /// A closed-around tube that stands from 0 to 2
    inline TreeGeometry MakeTrunk(const TreeShape& shape) {
        TreeGeometry result;
        for (uint32_t ring = 0; ring < shape.rings; ++ring) {
            for (uint32_t segment = 0; segment < shape.segments; ++segment) {
                const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(segment) / static_cast<float>(shape.segments);
                const float x = std::cos(angle);
                const float z = std::sin(angle);
                result.Add(x * 0.2f, 2.0f * static_cast<float>(ring) / static_cast<float>(shape.rings - 1), z * 0.2f, x, z);
            }
        }
        for (uint32_t ring = 0; ring + 1 < shape.rings; ++ring) {
            for (uint32_t segment = 0; segment < shape.segments; ++segment) {
                const auto at = [&shape](uint32_t r, uint32_t s) { return static_cast<uint16_t>(r * shape.segments + s % shape.segments); };
                result.Quad(at(ring, segment), at(ring + 1, segment), at(ring + 1, segment + 1), at(ring, segment + 1));
            }
        }
        return result;
    }

    /// A block of separate quads above the trunk
    inline TreeGeometry MakeCrown(const TreeShape& shape) {
        TreeGeometry result;
        const uint32_t side = shape.cardsPerSide;
        for (uint32_t i = 0; i < side * side * side; ++i) {
            const float x = static_cast<float>(i % side) * 0.5f - 1.0f;
            const float y = static_cast<float>(i / side % side) * 0.5f + 2.0f;
            const float z = static_cast<float>(i / (side * side)) * 0.5f - 1.0f;
            result.Quad(result.Add(x, y, z, 0.0f, 1.0f), result.Add(x + 0.3f, y, z, 0.0f, 1.0f), result.Add(x + 0.3f, y + 0.3f, z, 0.0f, 1.0f), result.Add(x, y + 0.3f, z, 0.0f, 1.0f));
        }
        return result;
    }

    /// One node of one mesh: the trunk under an opaque material, the crown under a masked two-sided one
    inline Vector<uint8_t> MakeTreeGlb(const TreeShape& shape = {}) {
        GlbBuilder builder;
        const String trunk = MakeTrunk(shape).Primitive(builder, 0);
        const String crown = MakeCrown(shape).Primitive(builder, 1);
        return builder.Build(Format(R"("materials":[{{"name":"bark"}},{{"name":"leaves","alphaMode":"MASK","doubleSided":true}}],)"
                                    R"("meshes":[{{"name":"tree","primitives":[{},{}]}}],)"
                                    R"("nodes":[{{"name":"tree","mesh":0,"translation":[1,0,0],"extras":{{"model":"oak"}},"extensions":{{"EXT_other":{{"kept":7}}}}}}],)"
                                    R"("scenes":[{{"nodes":[0]}}],"extensionsUsed":["EXT_other"])",
                                    trunk, crown));
    }

    /// A trunk with levels of another maker: node 1, its level, has a child with a mesh of its own. @p extraNode adds members to node 1
    inline Vector<uint8_t> MakeForeignLodGlb(StringView extraNode = {}) {
        const TreeGeometry trunk = MakeTrunk(TreeShape{});
        GlbBuilder builder;
        const String primitive = trunk.Primitive(builder, 0);
        return builder.Build(Format(R"("materials":[{{}}],"meshes":[{{"primitives":[{}]}}],)"
                                    R"("nodes":[{{"mesh":0,"extensions":{{"MSFT_lod":{{"ids":[1]}}}},"extras":{{"MSFT_screencoverage":[0.5,0.1]}}}},)"
                                    R"({{"mesh":0,"children":[2]{}}},{{"mesh":0}}],)"
                                    R"("extensionsUsed":["MSFT_lod"],"extensionsRequired":["MSFT_lod"])",
                                    primitive, extraNode));
    }

}  // namespace BECore::Tests
