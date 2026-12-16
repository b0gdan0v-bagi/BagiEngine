#include <BECore/Renderer/Environment/EnvironmentBake.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <Common/Printers.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr double kPi = std::numbers::pi;
        constexpr uint32_t kSmallWidth = 64;
        constexpr uint32_t kSmallHeight = 32;
        constexpr uint32_t kSmallLevels = 4;

        EnvironmentSource FilledSource(uint32_t width, uint32_t height, const Vec3& radiance) {
            EnvironmentSource source{width, height, {}};
            source.texels.assign(static_cast<size_t>(width) * height, radiance);
            return source;
        }

        /// The solid angle of a texel of row @p y of an image @p height rows high and @p width wide
        double TexelSolidAngle(uint32_t width, uint32_t height, uint32_t y) {
            const double rowHeight = kPi / height;
            const double top = kPi / 2.0 - y * rowHeight;
            return 2.0 * kPi / width * (std::sin(top) - std::sin(top - rowHeight));
        }

        size_t LevelOffset(const EnvironmentData& data, uint32_t level) {
            return static_cast<size_t>(HdrImageTexelCount(data.width, data.height, level)) * kHdrImageComponents;
        }

        Vec3 TexelAt(const EnvironmentData& data, uint32_t level, uint32_t x, uint32_t y) {
            const uint32_t width = HdrImageLevelSide(data.width, level);
            const size_t index = LevelOffset(data, level) + (static_cast<size_t>(y) * width + x) * kHdrImageComponents;
            return {HalfToFloat(data.texels[index]), HalfToFloat(data.texels[index + 1]), HalfToFloat(data.texels[index + 2])};
        }

        /// The sum of radiance times solid angle over a level
        double LevelEnergy(const EnvironmentData& data, uint32_t level) {
            const uint32_t width = HdrImageLevelSide(data.width, level);
            const uint32_t height = HdrImageLevelSide(data.height, level);
            double energy = 0.0;
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    energy += TexelAt(data, level, x, y).x * TexelSolidAngle(width, height, y);
                }
            }
            return energy;
        }

        float LevelPeak(const EnvironmentData& data, uint32_t level) {
            const uint32_t width = HdrImageLevelSide(data.width, level);
            const uint32_t height = HdrImageLevelSide(data.height, level);
            float peak = 0.0f;
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    peak = std::max(peak, TexelAt(data, level, x, y).x);
                }
            }
            return peak;
        }

        EnvironmentData Bake(const EnvironmentSource& source, uint32_t levels = kSmallLevels) {
            const auto baked = BakeEnvironment(source, {kEnvironmentMaxWidth, levels});
            EXPECT_TRUE(baked.has_value()) << (baked.has_value() ? "" : baked.error().c_str());
            return baked.has_value() ? *baked : EnvironmentData{};
        }

        Vec3 Irradiance(const EnvironmentData& data, const Vec3& normal) {
            return EnvironmentIrradiance(Span<const Vec3, kShCoefficients>(data.irradiance.data(), kShCoefficients), normal);
        }

        /// A spread of unit directions that has no axis in it
        Vector<Vec3> TestNormals() {
            Vector<Vec3> normals;
            constexpr int kCount = 40;
            const double golden = kPi * (3.0 - std::sqrt(5.0));
            for (int i = 0; i < kCount; ++i) {
                const double y = 1.0 - 2.0 * (i + 0.5) / kCount;
                const double ring = std::sqrt(1.0 - y * y);
                normals.push_back({static_cast<float>(std::cos(golden * i) * ring), static_cast<float>(y), static_cast<float>(std::sin(golden * i) * ring)});
            }
            return normals;
        }

        /// The cosine integral of a source over the sphere divided by pi, summed texel by texel with the exact clamp
        Vec3 NumericIrradiance(const EnvironmentSource& source, const Vec3& normal) {
            double sum[3] = {};
            for (uint32_t y = 0; y < source.height; ++y) {
                const double solidAngle = TexelSolidAngle(source.width, source.height, y);
                for (uint32_t x = 0; x < source.width; ++x) {
                    const Vec3 light = EquirectDirection({(x + 0.5f) / source.width, (y + 0.5f) / source.height});
                    const double cosine = std::max(0.0f, Dot(normal, light));
                    const Vec3& radiance = source.texels[static_cast<size_t>(y) * source.width + x];
                    sum[0] += radiance.x * cosine * solidAngle;
                    sum[1] += radiance.y * cosine * solidAngle;
                    sum[2] += radiance.z * cosine * solidAngle;
                }
            }
            return {static_cast<float>(sum[0] / kPi), static_cast<float>(sum[1] / kPi), static_cast<float>(sum[2] / kPi)};
        }

        uint32_t TexelIndex(float coordinate, uint32_t size) {
            return static_cast<uint32_t>(coordinate * static_cast<float>(size));
        }

    }  // namespace

    TEST(EnvironmentBakeTest, ConstantSkyGivesTheConstantFromTheIrradianceAndEveryLevel) {
        const Vec3 sky{0.5f, 0.25f, 2.0f};
        const EnvironmentData data = Bake(FilledSource(kSmallWidth, kSmallHeight, sky));
        for (const Vec3& normal : TestNormals()) {
            const Vec3 irradiance = Irradiance(data, normal);
            EXPECT_NEAR(irradiance.x, sky.x, 2e-3f);
            EXPECT_NEAR(irradiance.y, sky.y, 2e-3f);
            EXPECT_NEAR(irradiance.z, sky.z, 2e-3f);
        }
        for (uint32_t level = 0; level < data.levelCount; ++level) {
            for (uint32_t y = 0; y < HdrImageLevelSide(data.height, level); ++y) {
                for (uint32_t x = 0; x < HdrImageLevelSide(data.width, level); ++x) {
                    const Vec3 texel = TexelAt(data, level, x, y);
                    ASSERT_NEAR(texel.x, sky.x, 2e-3f) << "level " << level;
                    ASSERT_NEAR(texel.z, sky.z, 4e-3f) << "level " << level;
                }
            }
        }
    }

    TEST(EnvironmentBakeTest, SkyOfTwoHalvesFollowsTheCosineIntegral) {
        constexpr float kBright = 4.0f;
        constexpr float kDim = 0.5f;
        EnvironmentSource source = FilledSource(kSmallWidth, kSmallHeight, {kDim, kDim, kDim});
        for (uint32_t y = 0; y < kSmallHeight / 2; ++y) {
            for (uint32_t x = 0; x < kSmallWidth; ++x) {
                source.texels[static_cast<size_t>(y) * kSmallWidth + x] = {kBright, kBright, kBright};
            }
        }
        const EnvironmentData data = Bake(source);
        const Vec3 up = Irradiance(data, {0.0f, 1.0f, 0.0f});
        const Vec3 down = Irradiance(data, {0.0f, -1.0f, 0.0f});
        EXPECT_GT(up.x, down.x);
        EXPECT_NEAR(up.x, kBright, 0.1f);
        EXPECT_NEAR(down.x, kDim, 0.1f);
        for (const Vec3& normal : TestNormals()) {
            // A sky that is a function of height only is inside the band limit's reach but for the step's edge
            EXPECT_NEAR(Irradiance(data, normal).x, NumericIrradiance(source, normal).x, 0.02f) << normal.x << " " << normal.y << " " << normal.z;
        }
    }

    TEST(EnvironmentBakeTest, OneBrightTexelFollowsTheBandLimitedCosine) {
        constexpr uint32_t kX = 10;
        constexpr uint32_t kY = 20;
        constexpr float kPower = 100.0f;
        EnvironmentSource source = FilledSource(kSmallWidth, kSmallHeight, {});
        source.texels[static_cast<size_t>(kY) * kSmallWidth + kX] = {kPower, kPower, kPower};
        const EnvironmentData data = Bake(source);
        const Vec3 light = EquirectDirection({(kX + 0.5f) / kSmallWidth, (kY + 0.5f) / kSmallHeight});
        const double peak = kPower * TexelSolidAngle(kSmallWidth, kSmallHeight, kY) / kPi;
        for (const Vec3& normal : TestNormals()) {
            const double mu = Dot(normal, light);
            // The three bands of the clamped cosine, by the addition theorem of the harmonics: sum over bands of A_l (2 l + 1) / (4 pi) P_l(mu)
            const double bands = kPi * 1.0 + (2.0 * kPi / 3.0) * 3.0 * mu + (kPi / 4.0) * 5.0 * (1.5 * mu * mu - 0.5);
            const double expected = std::max(0.0, peak * bands / (4.0 * kPi));
            EXPECT_NEAR(Irradiance(data, normal).x, expected, 1e-3 * peak) << "mu " << mu;
            // And that is the clamped cosine to within what nine terms can do
            EXPECT_NEAR(Irradiance(data, normal).x, peak * std::max(0.0, mu), 0.2 * peak) << "mu " << mu;
        }
    }

    TEST(EnvironmentBakeTest, RougherLevelsBlurABrightDiscAndKeepItsEnergy) {
        EnvironmentSource source = FilledSource(kSmallWidth, kSmallHeight, {});
        const Vec3 centre = Vec3{0.8f, 0.2f, -0.5f}.Normalized();
        for (uint32_t y = 0; y < kSmallHeight; ++y) {
            for (uint32_t x = 0; x < kSmallWidth; ++x) {
                const Vec3 direction = EquirectDirection({(x + 0.5f) / kSmallWidth, (y + 0.5f) / kSmallHeight});
                if (Dot(direction, centre) > std::cos(0.12f)) {
                    source.texels[static_cast<size_t>(y) * kSmallWidth + x] = {500.0f, 500.0f, 500.0f};
                }
            }
        }
        const EnvironmentData data = Bake(source);
        for (uint32_t i = 0; i < source.texels.size(); ++i) {
            const uint32_t x = i % kSmallWidth;
            const uint32_t y = i / kSmallWidth;
            ASSERT_EQ(TexelAt(data, 0, x, y).x, source.texels[i].x) << x << "," << y;
        }
        float previousPeak = LevelPeak(data, 0);
        const double energy = LevelEnergy(data, 0);
        ASSERT_GT(energy, 0.0);
        for (uint32_t level = 1; level < data.levelCount; ++level) {
            const float peak = LevelPeak(data, level);
            EXPECT_LT(peak, previousPeak) << "level " << level;
            EXPECT_NEAR(LevelEnergy(data, level) / energy, 1.0, 0.15) << "level " << level;
            previousPeak = peak;
        }
    }

    TEST(EnvironmentBakeTest, ATexelLandsInLevelZeroWhereEquirectUvSaysAfterTheSourceIsReduced) {
        constexpr uint32_t kSourceWidth = 128;
        constexpr uint32_t kSourceHeight = 64;
        constexpr uint32_t kMaxWidth = 64;
        const Vec3 directions[] = {Vec3{0.99f, 0.1f, 0.05f}.Normalized(), Vec3{0.05f, 0.02f, -1.0f}.Normalized(), Vec3{0.1f, 0.99f, 0.1f}.Normalized(), Vec3{-0.6f, -0.4f, 0.7f}.Normalized()};
        for (const Vec3& direction : directions) {
            const Vec2 uv = EquirectUv(direction);
            EnvironmentSource source = FilledSource(kSourceWidth, kSourceHeight, {});
            source.texels[static_cast<size_t>(TexelIndex(uv.y, kSourceHeight)) * kSourceWidth + TexelIndex(uv.x, kSourceWidth)] = {8.0f, 8.0f, 8.0f};
            const auto baked = BakeEnvironment(source, {kMaxWidth, 3});
            ASSERT_TRUE(baked.has_value());
            ASSERT_EQ(baked->width, kMaxWidth);
            uint32_t bestX = 0;
            uint32_t bestY = 0;
            float best = -1.0f;
            for (uint32_t y = 0; y < baked->height; ++y) {
                for (uint32_t x = 0; x < baked->width; ++x) {
                    if (const float value = TexelAt(*baked, 0, x, y).x; value > best) {
                        best = value;
                        bestX = x;
                        bestY = y;
                    }
                }
            }
            EXPECT_EQ(bestX, TexelIndex(uv.x, baked->width));
            EXPECT_EQ(bestY, TexelIndex(uv.y, baked->height));
            EXPECT_FLOAT_EQ(best, 2.0f);  // a quarter of the bright texel: the box of four
        }
    }

    TEST(EnvironmentBakeTest, ASourceNarrowerThanTheMaximumStaysItsOwnSize) {
        const EnvironmentData data = Bake(FilledSource(32, 16, {1.0f, 1.0f, 1.0f}), 3);
        EXPECT_EQ(data.width, 32u);
        EXPECT_EQ(data.height, 16u);
        EXPECT_TRUE(data.Validate().has_value());
    }

    TEST(EnvironmentBakeTest, ABakeIsTheSameEveryTimeAndPassesTheFileChecks) {
        EnvironmentSource source = FilledSource(kSmallWidth, kSmallHeight, {0.1f, 0.2f, 0.3f});
        source.texels[100] = {50.0f, 20.0f, 5.0f};
        const EnvironmentData first = Bake(source);
        const EnvironmentData second = Bake(source);
        EXPECT_EQ(first.texels, second.texels);
        EXPECT_EQ(first.irradiance, second.irradiance);
        EXPECT_TRUE(first.Validate().has_value());
    }

    TEST(EnvironmentBakeTest, ACubeFaceLandsWhereItsAxisIs) {
        constexpr uint32_t kSide = 16;
        const Vec3 colours[kCubeFaceCount] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 1.0f}};
        Array<EnvironmentSource, kCubeFaceCount> faces;
        for (size_t i = 0; i < kCubeFaceCount; ++i) {
            faces[i] = FilledSource(kSide, kSide, colours[i]);
        }
        const auto sky = EnvironmentSourceFromCube(Span<const EnvironmentSource, kCubeFaceCount>(faces.data(), kCubeFaceCount));
        ASSERT_TRUE(sky.has_value());
        EXPECT_EQ(sky->width, 2 * kSide);
        EXPECT_EQ(sky->height, kSide);
        const Vec3 axes[kCubeFaceCount] = {{1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -1.0f}};
        for (size_t i = 0; i < kCubeFaceCount; ++i) {
            // The poles and +Z sit on the edge of the image: step one texel inside, which stays in the face
            const Vec2 uv = EquirectUv(axes[i]);
            const uint32_t x = std::clamp(TexelIndex(uv.x, sky->width), 1u, sky->width - 2);
            const uint32_t y = std::clamp(TexelIndex(uv.y, sky->height), 0u, sky->height - 1);
            const Vec3& texel = sky->texels[static_cast<size_t>(y) * sky->width + x];
            EXPECT_EQ(texel, colours[i]) << "face " << i;
        }
    }

    TEST(EnvironmentBakeTest, CubeFacesFollowTheOpenGlTable) {
        constexpr uint32_t kSide = 64;
        Array<EnvironmentSource, kCubeFaceCount> faces;
        for (EnvironmentSource& face : faces) {
            face = FilledSource(kSide, kSide, {});
        }
        // +X: the red channel is the column, the green one the row of the face
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                faces[0].texels[static_cast<size_t>(y) * kSide + x] = {static_cast<float>(x) / (kSide - 1), static_cast<float>(y) / (kSide - 1), 0.0f};
            }
        }
        const auto sky = EnvironmentSourceFromCube(Span<const EnvironmentSource, kCubeFaceCount>(faces.data(), kCubeFaceCount));
        ASSERT_TRUE(sky.has_value());
        const auto at = [&](float u, float v) { return sky->texels[static_cast<size_t>(TexelIndex(v, sky->height)) * sky->width + TexelIndex(u, sky->width)]; };
        // Toward +Z along the equator (u grows from 0.75 to 1) the column falls (`s` is -rz); below the equator the row grows (upright)
        EXPECT_LT(at(0.82f, 0.5f).x, at(0.68f, 0.5f).x);
        EXPECT_GT(at(0.75f, 0.58f).y, at(0.75f, 0.42f).y);
        EXPECT_NEAR(at(0.75f, 0.5f).x, 0.5f, 0.05f);
        EXPECT_NEAR(at(0.75f, 0.5f).y, 0.5f, 0.05f);
    }

    TEST(EnvironmentBakeTest, TheBakeRefusesWhatItCannotMakeALevelOf) {
        const EnvironmentSource good = FilledSource(kSmallWidth, kSmallHeight, {1.0f, 1.0f, 1.0f});
        EXPECT_FALSE(BakeEnvironment(FilledSource(kSmallWidth, kSmallHeight + 2, {}), {}).has_value());
        EXPECT_FALSE(BakeEnvironment(FilledSource(14, 7, {}), {kEnvironmentMaxWidth, 2}).has_value());
        EnvironmentSource wrongCount = good;
        wrongCount.texels.pop_back();
        EXPECT_FALSE(BakeEnvironment(wrongCount, {}).has_value());
        EXPECT_FALSE(BakeEnvironment(good, {kEnvironmentMaxWidth, 0}).has_value());
        // 64 x 32 has at most seven levels (64 down to 1)
        EXPECT_FALSE(BakeEnvironment(good, {kEnvironmentMaxWidth, 8}).has_value());
        EXPECT_TRUE(BakeEnvironment(good, {kEnvironmentMaxWidth, 7}).has_value());
        EXPECT_FALSE(BakeEnvironment(good, {kEnvironmentMaxWidth + 2, 2}).has_value());
        EXPECT_FALSE(BakeEnvironment(good, {15, 2}).has_value());
        EXPECT_FALSE(BakeEnvironment(good, {8, 2}).has_value());
    }

    TEST(EnvironmentBakeTest, TheCubeConversionRefusesFacesThatDoNotMatch) {
        Array<EnvironmentSource, kCubeFaceCount> faces;
        for (EnvironmentSource& face : faces) {
            face = FilledSource(16, 16, {1.0f, 1.0f, 1.0f});
        }
        const auto convert = [&] { return EnvironmentSourceFromCube(Span<const EnvironmentSource, kCubeFaceCount>(faces.data(), kCubeFaceCount)); };
        EXPECT_TRUE(convert().has_value());
        faces[3] = FilledSource(8, 8, {});
        EXPECT_FALSE(convert().has_value());
        faces[3] = FilledSource(16, 8, {});
        EXPECT_FALSE(convert().has_value());
        faces[3] = FilledSource(16, 16, {});
        faces[3].texels.pop_back();
        EXPECT_FALSE(convert().has_value());
        for (EnvironmentSource& face : faces) {
            face = FilledSource(4, 4, {});
        }
        EXPECT_FALSE(convert().has_value());
    }

    TEST(EnvironmentBakeTest, ABrightSunNaNAndNegativeTexelsMakeNoNaNAndStayInTheHalfRange) {
        EnvironmentSource source = FilledSource(kSmallWidth, kSmallHeight, {0.2f, 0.2f, 0.2f});
        source.texels[300] = {1e6f, 1e6f, 1e6f};
        source.texels[301] = {std::numeric_limits<float>::quiet_NaN(), -5.0f, std::numeric_limits<float>::infinity()};
        const EnvironmentData data = Bake(source);
        for (uint16_t half : data.texels) {
            const float value = HalfToFloat(half);
            ASSERT_TRUE(std::isfinite(value));
            ASSERT_GE(value, 0.0f);
            ASSERT_LE(value, kHalfMax);
        }
        for (const Vec3& coefficient : data.irradiance) {
            EXPECT_TRUE(std::isfinite(coefficient.x) && std::isfinite(coefficient.y) && std::isfinite(coefficient.z));
        }
        EXPECT_FLOAT_EQ(TexelAt(data, 0, 300 % kSmallWidth, 300 / kSmallWidth).x, kHalfMax);
        // NaN and a negative are 0, an infinity the largest half
        EXPECT_FLOAT_EQ(TexelAt(data, 0, 301 % kSmallWidth, 301 / kSmallWidth).x, 0.0f);
        EXPECT_FLOAT_EQ(TexelAt(data, 0, 301 % kSmallWidth, 301 / kSmallWidth).y, 0.0f);
        EXPECT_FLOAT_EQ(TexelAt(data, 0, 301 % kSmallWidth, 301 / kSmallWidth).z, kHalfMax);
        EXPECT_TRUE(data.Validate().has_value());
    }

}  // namespace BECore::Tests
