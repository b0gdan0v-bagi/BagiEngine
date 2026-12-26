#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Utils/FunctionRef.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr float kNear = 1e-4f;
        constexpr int kLatitudeSteps = 256;
        constexpr int kLongitudeSteps = 512;
        constexpr int kFogSteps = 40000;

        /// The lobe factors of the cosine convolution per band, which the coefficients of the contract carry
        constexpr float kBandFactors[3] = {kPi, 2.0f * kPi / 3.0f, kPi / 4.0f};

        size_t BandOf(size_t index) {
            return index == 0 ? 0 : (index < 4 ? 1 : 2);
        }

        Vec3 DirectionAt(float polar, float azimuth) {
            return {std::sin(polar) * std::cos(azimuth), std::cos(polar), std::sin(polar) * std::sin(azimuth)};
        }

        /// The sphere sum of `f(direction) * weight` over a grid of equal solid angle bands (midpoints in the polar angle)
        void ForEachSphereSample(FunctionRef<void(const Vec3&, double)> visit) {
            const double dPolar = std::numbers::pi / kLatitudeSteps;
            const double dAzimuth = 2.0 * std::numbers::pi / kLongitudeSteps;
            for (int i = 0; i < kLatitudeSteps; ++i) {
                const double polar = (i + 0.5) * dPolar;
                const double solidAngle = std::sin(polar) * dPolar * dAzimuth;
                for (int j = 0; j < kLongitudeSteps; ++j) {
                    const double azimuth = (j + 0.5) * dAzimuth;
                    visit(DirectionAt(static_cast<float>(polar), static_cast<float>(azimuth)), solidAngle);
                }
            }
        }

        /// The coefficients of a sky as the contract defines them, by a brute-force projection on `ShBasis`, each band times its lobe factor,
        /// the whole over pi
        Array<Vec3, kShCoefficients> ProjectSky(FunctionRef<Vec3(const Vec3&)> radiance) {
            Array<double, kShCoefficients * 3> sums{};
            ForEachSphereSample([&](const Vec3& direction, double solidAngle) {
                const Vec3 colour = radiance(direction);
                const Array<float, kShCoefficients> basis = ShBasis(direction);
                for (size_t i = 0; i < kShCoefficients; ++i) {
                    sums[i * 3 + 0] += static_cast<double>(colour.x) * basis[i] * solidAngle;
                    sums[i * 3 + 1] += static_cast<double>(colour.y) * basis[i] * solidAngle;
                    sums[i * 3 + 2] += static_cast<double>(colour.z) * basis[i] * solidAngle;
                }
            });
            Array<Vec3, kShCoefficients> coefficients;
            for (size_t i = 0; i < kShCoefficients; ++i) {
                const double scale = kBandFactors[BandOf(i)] / std::numbers::pi;
                coefficients[i] = {static_cast<float>(sums[i * 3 + 0] * scale), static_cast<float>(sums[i * 3 + 1] * scale), static_cast<float>(sums[i * 3 + 2] * scale)};
            }
            return coefficients;
        }

        void ExpectNear(const Vec3& actual, const Vec3& expected, float tolerance) {
            EXPECT_NEAR(actual.x, expected.x, tolerance);
            EXPECT_NEAR(actual.y, expected.y, tolerance);
            EXPECT_NEAR(actual.z, expected.z, tolerance);
        }

        PbrSurface Surface(float metallic, float roughness) {
            PbrSurface surface;
            surface.albedo = {0.8f, 0.4f, 0.2f};
            surface.metallic = metallic;
            surface.roughness = roughness;
            return surface;
        }

        /// The optical depth by small steps (the midpoint rule, in double), the check of the closed form
        double SteppedOpticalDepth(double density, double falloff, double baseHeight, double cameraHeight, double pointHeight, double distance, double startDistance) {
            if (distance <= startDistance) {
                return 0.0;
            }
            const double length = distance - startDistance;
            const double step = length / kFogSteps;
            double sum = 0.0;
            for (int i = 0; i < kFogSteps; ++i) {
                const double t = startDistance + (i + 0.5) * step;
                const double height = cameraHeight + (pointHeight - cameraHeight) * t / distance;
                sum += density * std::exp(-falloff * (height - baseHeight)) * step;
            }
            return sum;
        }

        void ExpectDepth(float density, float falloff, float baseHeight, float cameraHeight, float pointHeight, float distance, float start) {
            const double expected = SteppedOpticalDepth(density, falloff, baseHeight, cameraHeight, pointHeight, distance, start);
            const float actual = FogOpticalDepth(density, falloff, baseHeight, cameraHeight, pointHeight, distance, start);
            EXPECT_NEAR(actual, expected, 1e-4 + 1e-4 * std::abs(expected)) << "falloff " << falloff << " camera " << cameraHeight << " point " << pointHeight << " distance " << distance;
        }

    }  // namespace

    TEST(EnvironmentShadingTest, APairKeepsEachSkyInItsHalfAtEveryLevelALodBlends) {
        constexpr float kSkyHeight = 32.0f;
        constexpr float kTexelNear = 1e-3f;
        for (const float lod : {0.0f, 0.5f, 1.0f, 2.5f, 3.0f, 5.0f}) {
            for (const float level : {std::floor(lod), std::ceil(lod)}) {
                SCOPED_TRACE(::testing::Message() << "lod " << lod << " level " << level);
                const float levelHeight = kSkyHeight / std::exp2(level);
                // The row the bilinear filter of this level starts at, of the pair's 2 * levelHeight rows
                const auto row = [&](float v, bool second) { return EnvironmentPairUv({0.3f, v}, second, lod, kSkyHeight).y * 2.0f * levelHeight - 0.5f; };
                EXPECT_GE(row(0.0f, false), -kTexelNear);
                EXPECT_LE(row(1.0f, false), levelHeight - 1.0f + kTexelNear) << "the first sky reads the second";
                EXPECT_GE(row(0.0f, true), levelHeight - kTexelNear) << "the second sky reads the first";
                EXPECT_LE(row(1.0f, true), 2.0f * levelHeight - 1.0f + kTexelNear);
            }
        }
    }

    TEST(EnvironmentShadingTest, APairUvAwayFromThePolesIsTheSkyUvInItsHalf) {
        const Vec2 first = EnvironmentPairUv({0.3f, 0.4f}, false, 1.5f, 32.0f);
        const Vec2 second = EnvironmentPairUv({0.3f, 0.4f}, true, 1.5f, 32.0f);
        EXPECT_EQ(first.x, 0.3f);
        EXPECT_EQ(second.x, 0.3f);
        EXPECT_NEAR(first.y, 0.2f, kNear);
        EXPECT_NEAR(second.y, 0.7f, kNear);
        // A level of one row has no other place to read than its own row
        EXPECT_NEAR(EnvironmentPairUv({0.3f, 0.9f}, false, 5.0f, 32.0f).y, 0.25f, kNear);
    }

    TEST(EnvironmentShadingTest, EquirectCentreIsMinusZAndPlusXIsAThreeQuarters) {
        const Vec2 centre = EquirectUv({0.0f, 0.0f, -1.0f});
        EXPECT_NEAR(centre.x, 0.5f, kNear);
        EXPECT_NEAR(centre.y, 0.5f, kNear);

        const Vec2 right = EquirectUv({1.0f, 0.0f, 0.0f});
        EXPECT_NEAR(right.x, 0.75f, kNear);
        EXPECT_NEAR(right.y, 0.5f, kNear);

        EXPECT_NEAR(EquirectUv({-1.0f, 0.0f, 0.0f}).x, 0.25f, kNear);
        EXPECT_NEAR(EquirectUv({0.0f, 1.0f, 0.0f}).y, 0.0f, kNear) << "row 0 is up";
        EXPECT_NEAR(EquirectUv({0.0f, -1.0f, 0.0f}).y, 1.0f, kNear);
    }

    TEST(EnvironmentShadingTest, EquirectRoundTripsDirectionsAndPoints) {
        const Vec3 diagonal = Vec3{0.3f, 0.5f, 0.6f}.Normalized();
        const Vec3 directions[] = {{0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}, diagonal, Vec3{-0.7f, -0.2f, 0.4f}.Normalized()};
        for (const Vec3& direction : directions) {
            ExpectNear(EquirectDirection(EquirectUv(direction)), direction, kNear);
        }

        for (float u = 0.05f; u < 1.0f; u += 0.1f) {
            for (float v = 0.05f; v < 1.0f; v += 0.1f) {
                const Vec3 direction = EquirectDirection({u, v});
                EXPECT_NEAR(direction.Length(), 1.0f, kNear);
                const Vec2 back = EquirectUv(direction);
                EXPECT_NEAR(back.x, u, kNear);
                EXPECT_NEAR(back.y, v, kNear);
            }
        }
    }

    TEST(EnvironmentShadingTest, RotateAboutYIsTheRightHandedTurn) {
        // A quarter turn takes +X to -Z (the right-handed turn about +Y) and +Z to +X; the height stays
        ExpectNear(RotateAboutY({1.0f, 0.0f, 0.0f}, 0.0f, 1.0f), {0.0f, 0.0f, -1.0f}, kNear);
        ExpectNear(RotateAboutY({0.0f, 0.0f, 1.0f}, 0.0f, 1.0f), {1.0f, 0.0f, 0.0f}, kNear);
        ExpectNear(RotateAboutY({0.2f, 0.7f, -0.1f}, 1.0f, 0.0f), {0.2f, 0.7f, -0.1f}, kNear);
        const Vec3 original{0.2f, 0.7f, -0.1f};
        const Vec3 turned = RotateAboutY(original, 0.6f, 0.8f);
        EXPECT_NEAR(turned.y, 0.7f, kNear);
        EXPECT_NEAR(turned.Length(), original.Length(), kNear);
    }

    TEST(EnvironmentShadingTest, SkyDirectionLooksAlongTheCameraAtTheCentreAndAlongTheFrustumEdgesAtTheBorder) {
        // A camera that looks along -Z with Y up: right +X, up +Y. A fov of 90 degrees has a half height of 1; an aspect of 2 a half width of 2
        const Vec3 right{2.0f, 0.0f, 0.0f};
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const Vec3 forward{0.0f, 0.0f, -1.0f};
        ExpectNear(SkyDirection(0.0f, 0.0f, right, up, forward), forward, kNear);

        const float diagonal = std::sqrt(0.5f);
        ExpectNear(SkyDirection(0.0f, 1.0f, right, up, forward), Vec3{0.0f, diagonal, -diagonal}, kNear);
        ExpectNear(SkyDirection(0.0f, -1.0f, right, up, forward), Vec3{0.0f, -diagonal, -diagonal}, kNear);
        ExpectNear(SkyDirection(1.0f, 0.0f, right, up, forward), Vec3{2.0f, 0.0f, -1.0f}.Normalized(), kNear);
        ExpectNear(SkyDirection(-1.0f, 0.0f, right, up, forward), Vec3{-2.0f, 0.0f, -1.0f}.Normalized(), kNear);
        EXPECT_NEAR(SkyDirection(0.7f, -0.3f, right, up, forward).Length(), 1.0f, kNear);
    }

    TEST(EnvironmentShadingTest, SkyDirectionOfTheCentreLandsAtTheCentreOfTheImageAndTheUpEdgeAboveIt) {
        const Vec3 forward{0.0f, 0.0f, -1.0f};
        const Vec2 centre = EquirectUv(SkyDirection(0.0f, 0.0f, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, forward));
        EXPECT_NEAR(centre.x, 0.5f, kNear);
        EXPECT_NEAR(centre.y, 0.5f, kNear);
        const Vec2 top = EquirectUv(SkyDirection(0.0f, 1.0f, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, forward));
        EXPECT_LT(top.y, centre.y) << "row 0 of the image is up";
    }

    TEST(EnvironmentShadingTest, ASkyTurnedByAQuarterShowsItsPlusXAlongMinusZ) {
        // The lit shaders look up `RotateAboutY(direction, cos(yaw), -sin(yaw))`: the sky itself turns by the yaw, its +X toward -Z
        const float quarter = std::numbers::pi_v<float> / 2.0f;
        ExpectNear(RotateAboutY(Vec3{0.0f, 0.0f, -1.0f}, std::cos(quarter), -std::sin(quarter)), Vec3{1.0f, 0.0f, 0.0f}, kNear);
    }

    TEST(EnvironmentShadingTest, ShBasisIsOrthonormalOverTheSphere) {
        double gram[kShCoefficients][kShCoefficients] = {};
        ForEachSphereSample([&](const Vec3& direction, double solidAngle) {
            const Array<float, kShCoefficients> basis = ShBasis(direction);
            for (size_t i = 0; i < kShCoefficients; ++i) {
                for (size_t j = 0; j < kShCoefficients; ++j) {
                    gram[i][j] += static_cast<double>(basis[i]) * basis[j] * solidAngle;
                }
            }
        });
        for (size_t i = 0; i < kShCoefficients; ++i) {
            for (size_t j = 0; j < kShCoefficients; ++j) {
                EXPECT_NEAR(gram[i][j], i == j ? 1.0 : 0.0, 2e-3) << i << "," << j;
            }
        }
    }

    TEST(EnvironmentShadingTest, ConstantSkyGivesItsColourInEveryDirection) {
        const Vec3 sky{0.5f, 1.5f, 3.0f};
        const Array<Vec3, kShCoefficients> coefficients = ProjectSky([&](const Vec3&) { return sky; });
        const Vec3 normals[] = {{0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, Vec3{1.0f, 1.0f, 1.0f}.Normalized()};
        for (const Vec3& normal : normals) {
            ExpectNear(EnvironmentIrradiance(coefficients, normal), sky, 2e-3f);
        }
    }

    TEST(EnvironmentShadingTest, SkyBrightAboveIsBrighterUpThanDown) {
        const Array<Vec3, kShCoefficients> coefficients = ProjectSky([](const Vec3& direction) { return direction.y > 0.0f ? Vec3{4.0f, 4.0f, 4.0f} : Vec3{0.5f, 0.25f, 0.1f}; });
        const Vec3 up = EnvironmentIrradiance(coefficients, {0.0f, 1.0f, 0.0f});
        const Vec3 down = EnvironmentIrradiance(coefficients, {0.0f, -1.0f, 0.0f});
        const Vec3 side = EnvironmentIrradiance(coefficients, {1.0f, 0.0f, 0.0f});
        EXPECT_GT(up.x, down.x * 4.0f);
        EXPECT_GT(up.x, side.x);
        EXPECT_GT(side.x, down.x);
        // Up sees the bright half through the whole cosine lobe: the bright value, to the order's error
        EXPECT_NEAR(up.x, 4.0f, 0.5f);
        // Each channel follows its own sky: the dim half is orange
        EXPECT_GT(down.x, down.y);
        EXPECT_GT(down.y, down.z);
    }

    TEST(EnvironmentShadingTest, NegativeRingingIsClampedAtZero) {
        // A narrow bright spot at +Y: the truncated cosine lobe dips below 0 between 105 and 145 degrees from it, which the clamp cuts
        const Array<Vec3, kShCoefficients> coefficients = ProjectSky([](const Vec3& direction) { return direction.y > 0.97f ? Vec3{50.0f, 50.0f, 50.0f} : Vec3{}; });
        const Vec3 behind = Vec3{0.866f, -0.5f, 0.0f}.Normalized();
        const Array<float, kShCoefficients> basis = ShBasis(behind);
        float raw = 0.0f;
        for (size_t i = 0; i < kShCoefficients; ++i) {
            raw += coefficients[i].x * basis[i];
        }
        ASSERT_LT(raw, 0.0f) << "the fit must ring negative for the test to mean anything";
        const Vec3 clamped = EnvironmentIrradiance(coefficients, behind);
        EXPECT_EQ(clamped.x, 0.0f);
        EXPECT_EQ(clamped.y, 0.0f);
        EXPECT_EQ(clamped.z, 0.0f);
        EXPECT_GT(EnvironmentIrradiance(coefficients, {0.0f, 1.0f, 0.0f}).x, 1.0f);
    }

    TEST(EnvironmentShadingTest, LodIsTheRoughnessTimesTheTopLevelClamped) {
        EXPECT_FLOAT_EQ(EnvironmentLod(0.0f, 5.0f), 0.0f);
        EXPECT_FLOAT_EQ(EnvironmentLod(0.5f, 5.0f), 2.5f);
        EXPECT_FLOAT_EQ(EnvironmentLod(1.0f, 5.0f), 5.0f);
        EXPECT_FLOAT_EQ(EnvironmentLod(2.0f, 5.0f), 5.0f);
        EXPECT_FLOAT_EQ(EnvironmentLod(-1.0f, 5.0f), 0.0f);
        EXPECT_FLOAT_EQ(EnvironmentLod(0.7f, 0.0f), 0.0f) << "one level: always level 0";
    }

    TEST(EnvironmentShadingTest, ReflectionMirrorsTheViewAboutTheNormal) {
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const Vec3 toViewer = Vec3{1.0f, 1.0f, 0.0f}.Normalized();
        ExpectNear(ReflectionVector(up, toViewer), Vec3{-1.0f, 1.0f, 0.0f}.Normalized(), kNear);
        ExpectNear(ReflectionVector(up, up), up, kNear);
        const Vec3 slanted = Vec3{0.3f, 0.8f, -0.2f}.Normalized();
        EXPECT_NEAR(ReflectionVector(slanted, toViewer).Length(), 1.0f, kNear);
        EXPECT_NEAR(Dot(ReflectionVector(slanted, toViewer), slanted), Dot(toViewer, slanted), kNear);
    }

    TEST(EnvironmentShadingTest, FlatEnvironmentEqualsTheAmbientResponseTimesItsColour) {
        const Vec3 colour{0.6f, 0.9f, 1.4f};
        const Vec3 normal = Vec3{0.2f, 0.9f, 0.3f}.Normalized();
        const Vec3 toViewer = Vec3{0.5f, 0.6f, 0.6f}.Normalized();
        for (const float metallic : {0.0f, 0.5f, 1.0f}) {
            for (const float roughness : {0.1f, 0.6f, 1.0f}) {
                const PbrSurface surface = Surface(metallic, roughness);
                const Vec3 flat = PbrAmbientResponse(surface, normal, toViewer);
                ExpectNear(PbrEnvironmentResponse(surface, normal, toViewer, colour, colour, 1.0f), {flat.x * colour.x, flat.y * colour.y, flat.z * colour.z}, kNear);
            }
        }
    }

    TEST(EnvironmentShadingTest, EnvironmentResponseSplitsTheDiffuseAndTheSpecularRadiance) {
        const PbrSurface surface = Surface(0.0f, 0.5f);
        const Vec3 normal{0.0f, 1.0f, 0.0f};
        const Vec3 toViewer = Vec3{0.0f, 1.0f, 1.0f}.Normalized();
        const Vec3 irradiance{2.0f, 2.0f, 2.0f};
        const Vec3 prefiltered{10.0f, 0.0f, 0.0f};
        const Vec3 diffuse = PbrDiffuseColor(surface);
        const Vec3 specular = PbrAmbientSpecularResponse(surface, normal, toViewer);

        const Vec3 full = PbrEnvironmentResponse(surface, normal, toViewer, irradiance, prefiltered, 1.0f);
        EXPECT_NEAR(full.x, diffuse.x * 2.0f + specular.x * 10.0f, kNear);
        EXPECT_NEAR(full.y, diffuse.y * 2.0f, kNear) << "the prefiltered radiance has no green";

        ExpectNear(PbrEnvironmentResponse(surface, normal, toViewer, irradiance, prefiltered, 0.5f), full * 0.5f, kNear);
        ExpectNear(PbrEnvironmentResponse(surface, normal, toViewer, irradiance, prefiltered, 0.0f), {}, kNear);
    }

    TEST(EnvironmentShadingTest, OpticalDepthMatchesSteppedIntegrationOnVerticalHorizontalAndSlantedRays) {
        constexpr float kDensity = 0.05f;
        // Falloff 0 (plain distance fog), a tiny one (the series branch), a moderate and a large one
        for (const float falloff : {0.0f, 1e-4f, 0.02f, 0.3f, 3.0f}) {
            // A horizontal ray, below and above the base height
            ExpectDepth(kDensity, falloff, 2.0f, 0.5f, 0.5f, 30.0f, 0.0f);
            ExpectDepth(kDensity, falloff, 2.0f, 6.0f, 6.0f, 30.0f, 0.0f);
            // A vertical ray up and down, over the base height and across it
            ExpectDepth(kDensity, falloff, 2.0f, 0.0f, 12.0f, 12.0f, 0.0f);
            ExpectDepth(kDensity, falloff, 2.0f, 9.0f, -3.0f, 12.0f, 0.0f);
            // Slanted rays: the camera above the base and the point below it, and the other way, and both on one side
            ExpectDepth(kDensity, falloff, 2.0f, 8.0f, -1.0f, 25.0f, 0.0f);
            ExpectDepth(kDensity, falloff, 2.0f, -1.0f, 8.0f, 25.0f, 0.0f);
            ExpectDepth(kDensity, falloff, 2.0f, 5.0f, 9.0f, 40.0f, 0.0f);
            ExpectDepth(kDensity, falloff, 2.0f, -4.0f, -6.0f, 40.0f, 0.0f);
            // A start distance cuts the near part of the ray off
            ExpectDepth(kDensity, falloff, 2.0f, 8.0f, -1.0f, 25.0f, 10.0f);
        }
    }

    TEST(EnvironmentShadingTest, OpticalDepthOfPlainFogIsDensityTimesTheLengthAfterTheStart) {
        EXPECT_NEAR(FogOpticalDepth(0.1f, 0.0f, 0.0f, 3.0f, 9.0f, 20.0f, 0.0f), 2.0f, kNear);
        EXPECT_NEAR(FogOpticalDepth(0.1f, 0.0f, 0.0f, 3.0f, 9.0f, 20.0f, 5.0f), 1.5f, kNear);
    }

    TEST(EnvironmentShadingTest, OpticalDepthIsZeroWithNoDensityOrBeyondThePoint) {
        EXPECT_EQ(FogOpticalDepth(0.0f, 0.2f, 0.0f, 1.0f, 2.0f, 10.0f, 0.0f), 0.0f);
        EXPECT_EQ(FogOpticalDepth(-1.0f, 0.2f, 0.0f, 1.0f, 2.0f, 10.0f, 0.0f), 0.0f);
        EXPECT_EQ(FogOpticalDepth(0.1f, 0.2f, 0.0f, 1.0f, 2.0f, 10.0f, 10.0f), 0.0f) << "the start is at the point";
        EXPECT_EQ(FogOpticalDepth(0.1f, 0.2f, 0.0f, 1.0f, 2.0f, 10.0f, 15.0f), 0.0f) << "the start is beyond the point";
        EXPECT_EQ(FogOpticalDepth(0.1f, 0.2f, 0.0f, 1.0f, 2.0f, 0.0f, 0.0f), 0.0f) << "a point at the camera";
    }

    TEST(EnvironmentShadingTest, ThinnerAirAboveMakesTheFogLighterThanPlainFog) {
        const float plain = FogOpticalDepth(0.1f, 0.0f, 0.0f, 0.0f, 10.0f, 10.0f, 0.0f);
        const float decaying = FogOpticalDepth(0.1f, 0.4f, 0.0f, 0.0f, 10.0f, 10.0f, 0.0f);
        EXPECT_LT(decaying, plain);
        EXPECT_GT(decaying, 0.0f);
    }

    TEST(EnvironmentShadingTest, OpticalDepthOfAFogSeenFromFarAboveIsNeverNan) {
        // The density at the camera underflows to 0 while the fall of the ray makes the shape overflow: the ray is thick at its point
        const float seen = FogOpticalDepth(0.05f, 1.0f, 0.0f, 110.0f, -10.0f, 150.0f, 0.0f);
        EXPECT_FALSE(std::isnan(seen));
        ExpectDepth(0.05f, 1.0f, 0.0f, 110.0f, -10.0f, 150.0f, 0.0f);

        // Deep below the base height both ends overflow: an opaque fog, which is infinity and no number
        EXPECT_FALSE(std::isnan(FogOpticalDepth(0.05f, 1.0f, 0.0f, -100.0f, -110.0f, 10.0f, 0.0f)));
        EXPECT_FALSE(std::isnan(FogOpticalDepth(0.05f, 1.0f, 0.0f, -100.0f, -100.0f, 10.0f, 0.0f)));
    }

    TEST(EnvironmentShadingTest, FogApplyKeepsTheColourAtDepthZeroAndTheFogColourFarOff) {
        const Vec3 colour{0.2f, 0.5f, 0.9f};
        const Vec3 fog{0.7f, 0.7f, 0.8f};
        ExpectNear(FogApply(colour, fog, 0.0f), colour, kNear);
        ExpectNear(FogApply(colour, fog, 50.0f), fog, kNear);
        ExpectNear(FogApply(colour, fog, std::numeric_limits<float>::infinity()), fog, kNear);
        // One unit of depth keeps 1/e of the colour's difference from the fog
        const float keep = std::exp(-1.0f);
        ExpectNear(FogApply(colour, fog, 1.0f), fog + (colour - fog) * keep, kNear);
    }

}  // namespace BECore::Tests
