#include <BECore/Terrain/HeightField.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;

        /// 5 x 5 samples over 8 x 16 metres with one raised sample, so the two triangles of a cell beside it differ
        HeightField MakeBumpField() {
            Vector<float> samples(25, 0.0f);
            samples[1 * 5 + 1] = 4.0f;  // column 1, row 1: at (-2, -4)
            return Require(HeightField::FromSamples(std::move(samples), 5, {8.0f, 16.0f}));
        }

        Vector<uint8_t> ToBytes(const Vector<uint16_t>& raw) {
            Vector<uint8_t> bytes;
            for (const uint16_t value : raw) {
                bytes.push_back(static_cast<uint8_t>(value & 0xFF));
                bytes.push_back(static_cast<uint8_t>(value >> 8));
            }
            return bytes;
        }

    }  // namespace

    TEST(TerrainHeightFieldTest, AnswersTheSampleOnAVertex) {
        const HeightField field = MakeBumpField();

        EXPECT_NEAR(Require(field.HeightAt(-2.0f, -4.0f)), 4.0f, kTolerance);
        EXPECT_NEAR(Require(field.HeightAt(-4.0f, -8.0f)), 0.0f, kTolerance);
        EXPECT_NEAR(Require(field.HeightAt(4.0f, 8.0f)), 0.0f, kTolerance);
    }

    TEST(TerrainHeightFieldTest, SplitsACellFromItsNearCornerToItsFarOne) {
        const HeightField field = MakeBumpField();
        // The cell from the raised sample (-2, -4) to (0, 0): both triangles hold the raised corner, its diagonal falls from 4 to 0
        const float onDiagonal = Require(field.HeightAt(-1.0f, -2.0f));
        EXPECT_NEAR(onDiagonal, 2.0f, kTolerance);
        // The cell before it, from (-4, -8) to the raised sample: the diagonal rises, the two other corners are flat
        EXPECT_NEAR(Require(field.HeightAt(-3.0f, -6.0f)), 2.0f, kTolerance);
        // Off that diagonal on either side: a quarter along the one axis, three quarters along the other
        EXPECT_NEAR(Require(field.HeightAt(-3.5f, -5.0f)) /* along Z more */, 1.0f, kTolerance);
        EXPECT_NEAR(Require(field.HeightAt(-2.5f, -7.0f)) /* along X more */, 1.0f, kTolerance);
    }

    TEST(TerrainHeightFieldTest, NormalIsThatOfTheTriangle) {
        const HeightField field = MakeBumpField();
        // In the cell before the raised sample, the triangle toward +Z rises 4 m along its 2 m of X and nothing along Z
        const Vec3 normal = Require(field.NormalAt(-3.5f, -5.0f));
        const Vec3 expected = Vec3{-2.0f, 1.0f, 0.0f}.Normalized();

        EXPECT_NEAR(normal.x, expected.x, kTolerance);
        EXPECT_NEAR(normal.y, expected.y, kTolerance);
        EXPECT_NEAR(normal.z, expected.z, kTolerance);
    }

    TEST(TerrainHeightFieldTest, AnswersNothingOutside) {
        const HeightField field = MakeBumpField();

        EXPECT_FALSE(field.HeightAt(4.1f, 0.0f).has_value());
        EXPECT_FALSE(field.HeightAt(-4.1f, 0.0f).has_value());
        EXPECT_FALSE(field.HeightAt(0.0f, 8.1f).has_value());
        EXPECT_FALSE(field.HeightAt(0.0f, -8.1f).has_value());
        EXPECT_FALSE(field.NormalAt(4.1f, 0.0f).has_value());
        EXPECT_FALSE(field.HeightAt(std::numeric_limits<float>::quiet_NaN(), 0.0f).has_value());
        EXPECT_FALSE(HeightField{}.HeightAt(0.0f, 0.0f).has_value());
    }

    TEST(TerrainHeightFieldTest, DecodesLittleEndianSamplesBetweenTheTwoHeights) {
        Vector<uint16_t> raw(9, 0);
        raw[1] = 65535;
        raw[3] = 0x0100;
        const Vector<uint8_t> bytes = ToBytes(raw);
        const HeightField field = Require(HeightField::FromR16({bytes.data(), bytes.size()}, {2.0f, 2.0f}, -10.0f, 30.0f));

        ASSERT_EQ(field.Side(), 3u);
        EXPECT_FLOAT_EQ(field.Sample(0, 0), -10.0f);
        EXPECT_FLOAT_EQ(field.Sample(1, 0), 30.0f);
        EXPECT_NEAR(field.Sample(0, 1), -10.0f + 40.0f * 256.0f / 65535.0f, kTolerance);
    }

    TEST(TerrainHeightFieldTest, RefusesALengthThatIsNoSquareGridAndSaysWhy) {
        // Odd, no square, a square whose side is not 2^m + 1, and a side below the smallest
        for (const size_t length : {size_t{0}, size_t{17}, size_t{20}, size_t{32}, size_t{8}, size_t{2}}) {
            const Vector<uint8_t> bytes(length, 0);
            const auto field = HeightField::FromR16({bytes.data(), bytes.size()}, {2.0f, 2.0f}, 0.0f, 1.0f);

            ASSERT_FALSE(field.has_value()) << length;
            EXPECT_NE(field.error().find("2^m + 1"), String::npos) << field.error().c_str();
        }
    }

    TEST(TerrainHeightFieldTest, RefusesWhatCannotBeGround) {
        const Vector<uint8_t> bytes(18, 0);
        EXPECT_FALSE(HeightField::FromR16({bytes.data(), bytes.size()}, {0.0f, 2.0f}, 0.0f, 1.0f).has_value());
        EXPECT_FALSE(HeightField::FromR16({bytes.data(), bytes.size()}, {2.0f, 2.0f}, 1.0f, 0.0f).has_value());

        Vector<float> samples(9, 0.0f);
        samples[4] = std::numeric_limits<float>::infinity();
        EXPECT_FALSE(HeightField::FromSamples(std::move(samples), 3, {2.0f, 2.0f}).has_value());
        EXPECT_FALSE(HeightField::FromSamples(Vector<float>(8, 0.0f), 3, {2.0f, 2.0f}).has_value());
    }

}  // namespace BECore::Tests
