#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/Render3D/PbrShading.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kNear = 1e-4f;
        constexpr float kHalfPi = 1.57079632679f;
        constexpr int kLobeSteps = 800;
        /// Single scattering loses energy, so a lobe integrates to a little below 1; the margin is for the grid
        constexpr float kEnergyMargin = 0.02f;

        const Vec3 kUp{0.0f, 1.0f, 0.0f};

        Vec3 Direction(float polar, float azimuth) {
            return {std::sin(polar) * std::cos(azimuth), std::cos(polar), std::sin(polar) * std::sin(azimuth)};
        }

        bool IsFinite(const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        PbrSurface Dielectric(float roughness) {
            PbrSurface surface;
            surface.albedo = {0.8f, 0.4f, 0.2f};
            surface.roughness = roughness;
            return surface;
        }

        /// A white metal: no diffuse and a reflectance of 1 at every angle, so the response is the lobe alone
        PbrSurface Mirrorlike(float roughness) {
            PbrSurface surface;
            surface.metallic = 1.0f;
            surface.roughness = roughness;
            return surface;
        }

        /// The share of the incoming light of radiance 1 from all sides that the lobe sends to the viewer, in the physical units the model
        /// is written for (the engine's pi is divided out again)
        float LobeEnergy(const PbrSurface& surface, const Vec3& toViewer) {
            const float dPolar = kHalfPi / kLobeSteps;
            const float dAzimuth = 2.0f * std::numbers::pi_v<float> / kLobeSteps;
            double sum = 0.0;
            for (int i = 0; i < kLobeSteps; ++i) {
                const float polar = (static_cast<float>(i) + 0.5f) * dPolar;
                for (int j = 0; j < kLobeSteps; ++j) {
                    const float azimuth = (static_cast<float>(j) + 0.5f) * dAzimuth;
                    const Vec3 specular = PbrSpecularResponse(surface, kUp, toViewer, Direction(polar, azimuth));
                    sum += static_cast<double>(specular.x) * std::sin(polar) * dPolar * dAzimuth;
                }
            }
            return static_cast<float>(sum / std::numbers::pi_v<float>);
        }

    }  // namespace

    TEST(PbrShadingTest, DielectricDiffuseIsLambertWithoutTheSpecular) {
        const PbrSurface surface = Dielectric(1.0f);
        const Vec3 toLight = Vec3{0.3f, 1.0f, 0.2f}.Normalized();
        const float normalDotLight = Dot(kUp, toLight);
        const Vec3 diffuse = PbrDiffuseColor(surface) * normalDotLight;
        EXPECT_NEAR(diffuse.x, surface.albedo.x * normalDotLight, kNear);
        EXPECT_NEAR(diffuse.y, surface.albedo.y * normalDotLight, kNear);
        EXPECT_NEAR(diffuse.z, surface.albedo.z * normalDotLight, kNear);

        const Vec3 full = PbrLightResponse(surface, kUp, kUp, toLight);
        const Vec3 specular = PbrSpecularResponse(surface, kUp, kUp, toLight);
        EXPECT_NEAR(full.x, diffuse.x + specular.x, kNear);
        EXPECT_GT(specular.x, 0.0f);
    }

    TEST(PbrShadingTest, ATranslucentSurfacePassesItsDiffuseShareOfALightBehindItAlone) {
        PbrSurface surface = Dielectric(1.0f);
        const Vec3 behind = Vec3{0.3f, -1.0f, 0.2f}.Normalized();
        const Vec3 passed = PbrTransmissionResponse(surface, kUp, behind, 0.5f);
        EXPECT_NEAR(passed.x, surface.albedo.x * 0.5f * -behind.y, kNear);
        EXPECT_NEAR(passed.y, surface.albedo.y * 0.5f * -behind.y, kNear);
        EXPECT_EQ(PbrTransmissionResponse(surface, kUp, -behind, 0.5f), Vec3{}) << "a light on the viewer's side passes nothing";

        surface.metallic = 1.0f;
        EXPECT_EQ(PbrTransmissionResponse(surface, kUp, behind, 0.5f), Vec3{}) << "a metal has no diffuse to pass";
    }

    TEST(PbrShadingTest, SmoothSurfacePeaksAtTheMirrorDirectionAndRoughOneIsFlat) {
        const Vec3 toViewer = Direction(0.5f, 0.0f);
        const Vec3 mirror = Direction(0.5f, std::numbers::pi_v<float>);
        const Vec3 off = Direction(0.5f, std::numbers::pi_v<float> + 0.6f);

        const PbrSurface smooth = Dielectric(0.2f);
        EXPECT_GT(PbrSpecularResponse(smooth, kUp, toViewer, mirror).x, 100.0f * PbrSpecularResponse(smooth, kUp, toViewer, off).x);

        const PbrSurface rough = Dielectric(1.0f);
        const float atMirror = PbrSpecularResponse(rough, kUp, toViewer, mirror).x;
        const float away = PbrSpecularResponse(rough, kUp, toViewer, off).x;
        EXPECT_LT(atMirror, 3.0f * away);
        EXPECT_GT(atMirror, away);
    }

    TEST(PbrShadingTest, TheLobeNeverSendsMoreThanItReceives) {
        const float roughnesses[] = {0.3f, 0.6f, 1.0f};
        const float viewPolars[] = {0.0f, 1.0f};
        for (const float roughness : roughnesses) {
            for (const float viewPolar : viewPolars) {
                EXPECT_LE(LobeEnergy(Mirrorlike(roughness), Direction(viewPolar, 0.0f)), 1.0f + kEnergyMargin) << "roughness " << roughness << " view " << viewPolar;
            }
        }
        // Not vacuous: a smooth mirror gives back nearly all of what it gets
        EXPECT_GT(LobeEnergy(Mirrorlike(0.3f), kUp), 0.9f);
    }

    TEST(PbrShadingTest, ThePeakIsBoundedAtTheRoughnessFloor) {
        constexpr float kAlpha = kMinRoughness * kMinRoughness;
        constexpr float kBound = 0.25f / (kAlpha * kAlpha);
        float highest = 0.0f;
        for (int step = 1; step <= 90; ++step) {
            const Vec3 toLight = Direction(kHalfPi * static_cast<float>(step) / 91.0f, 0.0f);
            const Vec3 specular = PbrSpecularResponse(Mirrorlike(0.0f), kUp, kUp, toLight);
            ASSERT_TRUE(IsFinite(specular));
            highest = std::max(highest, specular.x);
        }
        EXPECT_LE(highest, kBound * (1.0f + kNear));
        const Vec3 straight = PbrSpecularResponse(Mirrorlike(0.0f), kUp, kUp, kUp);
        EXPECT_EQ(straight, PbrSpecularResponse(Mirrorlike(kMinRoughness), kUp, kUp, kUp));
    }

    TEST(PbrShadingTest, FresnelGoesFromTheDielectricF0ToOneAtGrazing) {
        // A white metal has F = 1 everywhere, so the ratio of a dielectric's lobe to it, over one geometry, is the Fresnel term of that geometry
        const auto fresnelAt = [](float polar) {
            const Vec3 toViewer = Direction(polar, 0.0f);
            const Vec3 toLight = Direction(polar, std::numbers::pi_v<float>);  // H is the normal, so only VH changes
            return PbrSpecularResponse(Dielectric(0.5f), kUp, toViewer, toLight).x / PbrSpecularResponse(Mirrorlike(0.5f), kUp, toViewer, toLight).x;
        };
        EXPECT_NEAR(fresnelAt(0.0f), kDielectricF0, kNear);
        EXPECT_GT(fresnelAt(kHalfPi - 0.02f), 0.85f);
        EXPECT_LE(fresnelAt(kHalfPi - 0.02f), 1.0f + kNear);
    }

    TEST(PbrShadingTest, AMetalHasNoDiffuseAndItsReflectanceIsItsAlbedo) {
        PbrSurface metal;
        metal.albedo = {1.0f, 0.5f, 0.25f};
        metal.metallic = 1.0f;
        EXPECT_EQ(PbrDiffuseColor(metal), Vec3{});
        EXPECT_EQ(PbrSpecularF0(metal), metal.albedo);
    }

    TEST(PbrShadingTest, ALightBehindTheSurfaceGivesNothing) {
        const Vec3 below = Vec3{0.2f, -1.0f, 0.0f}.Normalized();
        EXPECT_EQ(PbrLightResponse(Dielectric(0.5f), kUp, kUp, below), Vec3{});
        EXPECT_EQ(PbrLightResponse(Dielectric(0.5f), kUp, kUp, Vec3{1.0f, 0.0f, 0.0f}), Vec3{});
    }

    TEST(PbrShadingTest, NoNanAtZeroRoughnessAndAtGrazingView) {
        const Vec3 grazing{1.0f, 0.0f, 0.0f};
        const Vec3 opposite = -grazing;
        const float roughnesses[] = {0.0f, kMinRoughness, 1.0f, -1.0f, 4.0f};
        for (const float roughness : roughnesses) {
            for (const PbrSurface& surface : {Dielectric(roughness), Mirrorlike(roughness)}) {
                EXPECT_TRUE(IsFinite(PbrLightResponse(surface, kUp, grazing, kUp)));
                EXPECT_TRUE(IsFinite(PbrLightResponse(surface, kUp, grazing, Direction(1.0f, 0.0f))));
                EXPECT_TRUE(IsFinite(PbrLightResponse(surface, kUp, kUp, kUp)));
                EXPECT_TRUE(IsFinite(PbrLightResponse(surface, kUp, grazing, opposite)));
                EXPECT_TRUE(IsFinite(PbrAmbientResponse(surface, kUp, grazing)));
                EXPECT_TRUE(IsFinite(PbrAmbientResponse(surface, kUp, kUp)));
            }
        }
    }

    TEST(PbrShadingTest, AmbientIsTheDiffuseColorPlusABoundedReflection) {
        PbrSurface matte = Dielectric(1.0f);
        const Vec3 ambient = PbrAmbientResponse(matte, kUp, kUp);
        EXPECT_GE(ambient.x, PbrDiffuseColor(matte).x);
        EXPECT_LT(ambient.x - PbrDiffuseColor(matte).x, 0.1f);

        // A metal is not black without a light: the reflection is what it has
        const PbrSurface metal = Mirrorlike(0.5f);
        EXPECT_GT(PbrAmbientResponse(metal, kUp, kUp).x, 0.3f);
        // and what it reflects cannot exceed what the environment brings
        EXPECT_LE(PbrAmbientResponse(Mirrorlike(0.0f), kUp, kUp).x, 1.0f + kEnergyMargin);
    }

    TEST(PbrShadingTest, AWhiteTexelLeavesTheFactorsAndTheMapMultipliesThem) {
        const Vec2 white = PbrMetallicRoughness(0.5f, 0.8f, {1.0f, 1.0f, 1.0f});
        EXPECT_NEAR(white.x, 0.5f, kNear);
        EXPECT_NEAR(white.y, 0.8f, kNear);

        // glTF: roughness in green, metallic in blue, red is not read
        const Vec2 mapped = PbrMetallicRoughness(0.5f, 0.8f, {0.123f, 0.5f, 0.25f});
        EXPECT_NEAR(mapped.x, 0.125f, kNear);
        EXPECT_NEAR(mapped.y, 0.4f, kNear);
        EXPECT_EQ(PbrMetallicRoughness(0.5f, 0.8f, {0.0f, 0.5f, 0.25f}).x, PbrMetallicRoughness(0.5f, 0.8f, {1.0f, 0.5f, 0.25f}).x);
    }

    TEST(PbrShadingTest, OcclusionIsOneForAWhiteTexelOrZeroStrengthAndTheTexelAtFullStrength) {
        EXPECT_NEAR(PbrOcclusion(1.0f, 1.0f), 1.0f, kNear);
        EXPECT_NEAR(PbrOcclusion(0.3f, 1.0f), 1.0f, kNear);
        EXPECT_NEAR(PbrOcclusion(0.0f, 0.2f), 1.0f, kNear);
        EXPECT_NEAR(PbrOcclusion(1.0f, 0.2f), 0.2f, kNear);
        EXPECT_NEAR(PbrOcclusion(0.5f, 0.2f), 0.6f, kNear);
    }

    TEST(PbrShadingTest, EmissionIsTheFactorTimesTheTexelPerChannel) {
        PbrSurface surface;
        surface.emissive = {2.0f, 1.0f, 0.5f};
        const Vec3 white = PbrEmission(surface, {1.0f, 1.0f, 1.0f});
        EXPECT_NEAR(white.x, 2.0f, kNear);
        EXPECT_NEAR(white.z, 0.5f, kNear);

        const Vec3 tinted = PbrEmission(surface, {1.0f, 0.5f, 0.0f});
        EXPECT_NEAR(tinted.x, 2.0f, kNear);
        EXPECT_NEAR(tinted.y, 0.5f, kNear);
        EXPECT_NEAR(tinted.z, 0.0f, kNear);
        // a black factor shows nothing whatever the map says
        EXPECT_NEAR(PbrEmission(PbrSurface{}, {1.0f, 1.0f, 1.0f}).Length(), 0.0f, kNear);
    }

    TEST(PbrShadingTest, TheHighlightOfAMirrorPassesAHalfFloatAndIsHeldBelowIt) {
        constexpr float kBright = 20.0f;
        PbrSurface mirror;
        mirror.metallic = 1.0f;
        mirror.roughness = 0.0f;
        const Vec3 lit = PbrLightResponse(mirror, kUp, kUp, kUp) * kBright;
        ASSERT_GT(lit.x, kHalfMax);

        const Vec3 held = HoldHdr(lit);
        EXPECT_TRUE(IsFinite(held));
        EXPECT_LT(std::max({held.x, held.y, held.z}), kHalfMax);
    }

    static_assert(PbrDiffuseColor(PbrSurface{}).x == 1.0f);
    static_assert(PbrSpecularF0(PbrSurface{}).x == kDielectricF0);

    TEST(PbrShadingTest, CompileTimeChecks) {}

}  // namespace BECore::Tests
