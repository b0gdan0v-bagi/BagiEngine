// The thinning of foliage cards: whole cards dropped evenly through space and the rest grown, so a crown keeps its volume

#include <BECore/Model/ModelCardThin.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        struct Mesh {
            Vector<Vec3> positions;
            Vector<uint32_t> indices;

            /// A square of side @p side around @p middle in the plane of @p right and @p up, seen from one side or, with @p isTwoSided,
            /// from both by vertices of their own at the same places
            void AddCard(const Vec3& middle, const Vec3& right, const Vec3& up, float side, bool isTwoSided = false) {
                const Vec3 x = right * (side * 0.5f);
                const Vec3 y = up * (side * 0.5f);
                const Array<Vec3, 4> corners{middle - x - y, middle + x - y, middle + x + y, middle - x + y};
                for (int face = 0; face < (isTwoSided ? 2 : 1); ++face) {
                    const uint32_t first = static_cast<uint32_t>(positions.size());
                    for (const Vec3& corner : corners) {
                        positions.push_back(corner);
                    }
                    const Array<uint32_t, 6> order = face == 0 ? Array<uint32_t, 6>{0, 1, 2, 0, 2, 3} : Array<uint32_t, 6>{0, 2, 1, 0, 3, 2};
                    for (const uint32_t corner : order) {
                        indices.push_back(first + corner);
                    }
                }
            }

            [[nodiscard]] ModelMeshView View() const {
                return {positions, {}, {}, {}, indices};
            }
        };

        /// Cards on a ball of radius 1, evenly spread, each turned its own way
        Mesh Crown(int cards, float side) {
            Mesh mesh;
            constexpr float kGoldenAngle = 2.39996323f;
            for (int i = 0; i < cards; ++i) {
                const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(cards);
                const float ring = std::sqrt(1.0f - y * y);
                const float angle = kGoldenAngle * static_cast<float>(i);
                const Vec3 middle{ring * std::cos(angle), y, ring * std::sin(angle)};
                const Vec3 right = Cross(middle, {0.3f, 1.0f, 0.2f}).Normalized();
                mesh.AddCard(middle, right, Cross(right, middle).Normalized(), side);
            }
            return mesh;
        }

        float Area(Span<const Vec3> positions, Span<const uint32_t> indices) {
            float area = 0.0f;
            for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                const Vec3 a = positions[indices[i]];
                area += Cross(positions[indices[i + 1]] - a, positions[indices[i + 2]] - a).Length() * 0.5f;
            }
            return area;
        }

        /// Half the size of the box around @p positions, along its largest axis
        float Reach(Span<const Vec3> positions) {
            Vec3 low = positions[0];
            Vec3 high = positions[0];
            for (const Vec3& p : positions) {
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            return std::max({high.x - low.x, high.y - low.y, high.z - low.z}) * 0.5f;
        }

    }  // namespace

    TEST(ModelCardThinTest, ACrownKeepsItsAreaAndSizeWithTheRatiosShareOfTheCards) {
        const Mesh mesh = Crown(200, 0.1f);

        const ModelReducedMesh level = ThinModelCards(mesh.View(), 0.4f);

        EXPECT_NEAR(static_cast<double>(level.indices.size() / 3), 160.0, 2.0);
        EXPECT_EQ(level.positions.size(), level.vertices.size());
        const float area = Area(mesh.positions, mesh.indices);
        EXPECT_NEAR(Area(level.positions, level.indices), area, area * 0.01f);
        EXPECT_NEAR(Reach(level.positions), Reach(mesh.positions), 0.1f);
    }

    TEST(ModelCardThinTest, TheKeptCardsAreSpreadThroughSpaceAndNotOverTheFile) {
        // The file alternates between two clumps, so that every second card of the file would be one clump alone
        Mesh mesh;
        for (int i = 0; i < 40; ++i) {
            const float x = i % 2 == 0 ? -5.0f : 5.0f;
            mesh.AddCard({x, static_cast<float>(i / 2) * 0.5f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.2f);
        }

        const ModelReducedMesh level = ThinModelCards(mesh.View(), 0.5f);

        const auto left = static_cast<size_t>(std::count_if(level.positions.begin(), level.positions.end(), [](const Vec3& p) { return p.x < 0.0f; }));
        EXPECT_GT(left, level.positions.size() / 3);
        EXPECT_LT(left, level.positions.size() * 2 / 3);
    }

    TEST(ModelCardThinTest, ATwoSidedCardIsKeptOrDroppedAsOne) {
        Mesh mesh;
        for (int i = 0; i < 20; ++i) {
            mesh.AddCard({static_cast<float>(i), 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.5f, true);
        }

        const ModelReducedMesh level = ThinModelCards(mesh.View(), 0.5f);

        EXPECT_EQ(level.indices.size() / 3, 40u);
        // Both faces of every kept card: each of its places is there twice
        for (const Vec3& position : level.positions) {
            EXPECT_EQ(std::count(level.positions.begin(), level.positions.end(), position), 2);
        }
    }

    TEST(ModelCardThinTest, AKeptCardGrowsNoMoreThanTheCap) {
        constexpr float kSide = 0.1f;
        const Mesh mesh = Crown(100, kSide);

        const ModelReducedMesh level = ThinModelCards(mesh.View(), 0.001f);

        ASSERT_EQ(level.indices.size(), 6u);
        ASSERT_EQ(level.positions.size(), 4u);
        EXPECT_NEAR(Area(level.positions, level.indices), kSide * kSide * kMaxCardScale * kMaxCardScale, 1e-4f);
    }

    TEST(ModelCardThinTest, ALargeSurfaceIsSimplifiedAndNotThinned) {
        constexpr int kCells = 10;
        Mesh mesh;
        for (int row = 0; row <= kCells; ++row) {
            for (int column = 0; column <= kCells; ++column) {
                mesh.positions.push_back({static_cast<float>(column) / kCells, static_cast<float>(row) / kCells, 0.0f});
            }
        }
        for (uint32_t row = 0; row < kCells; ++row) {
            for (uint32_t column = 0; column < kCells; ++column) {
                const uint32_t corner = row * (kCells + 1) + column;
                for (const uint32_t index : {corner, corner + 1, corner + kCells + 2, corner, corner + kCells + 2, corner + kCells + 1}) {
                    mesh.indices.push_back(index);
                }
            }
        }

        const ModelReducedMesh level = ThinModelCards(mesh.View(), 0.25f);

        EXPECT_LE(level.indices.size() / 3, 50u);
        EXPECT_NEAR(Area(level.positions, level.indices), 1.0f, 1e-4f);
        for (size_t i = 0; i < level.vertices.size(); ++i) {
            EXPECT_EQ(level.positions[i], mesh.positions[level.vertices[i]]);
        }
    }

}  // namespace BECore::Tests
