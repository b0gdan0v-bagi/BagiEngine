#include <BECore/Math/Vec2.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kAspect = 16.0f / 9.0f;
        constexpr float kResolution = 1024.0f;
        constexpr float kTexelTolerance = 0.01f;
        /// How far inside its map the shader wants a point of a cascade, in clip space units (two to the map)
        constexpr float kFilterMargin = 2.0f * kShadowFilterReachTexels / kResolution;
        constexpr int kDepthSteps = 200;

        Camera3D MakeCamera() {
            Camera3D camera;
            camera.position = {3.0f, 6.0f, 11.0f};
            camera.target = {1.0f, 0.0f, -2.0f};
            camera.farPlane = 200.0f;
            return camera;
        }

        DirectionalShadow MakeShadow(uint32_t cascades = 4) {
            DirectionalShadow shadow;
            shadow.resolution = static_cast<uint32_t>(kResolution);
            shadow.cascades = cascades;
            shadow.distance = 60.0f;
            return shadow;
        }

        ShadowCascades Fit(const Camera3D& camera, const DirectionalShadow& shadow, const Vec3& direction = {-0.3f, -1.0f, -0.5f}, Span<const Optional<Aabb>> casters = {}) {
            return FitShadowCascades(camera, kAspect, direction, shadow, casters);
        }

        /// The point of the camera's view at view depth @p depth, at @p ndc of the picture
        Vec3 ViewPoint(const Camera3D& camera, const Vec2& ndc, float depth) {
            return camera.MakeRay(ndc, kAspect).PointAt(depth);
        }

        /// The first cascade that holds @p point as the shader chooses it, or -1
        int CascadeOf(const ShadowCascades& cascades, const Vec3& point) {
            for (uint32_t i = 0; i < cascades.count; ++i) {
                const Vec3 ndc = cascades.viewProjections[i].TransformPoint(point);
                if (std::abs(ndc.x) <= 1.0f - kFilterMargin && std::abs(ndc.y) <= 1.0f - kFilterMargin && ndc.z >= 0.0f && ndc.z <= 1.0f) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        /// World units along the light from depth 0 of the maps to depth 1
        float DepthRange(const ShadowCascades& cascades) {
            return 1.0f / Vec3{cascades.base(2, 0), cascades.base(2, 1), cascades.base(2, 2)}.Length();
        }

        Optional<Aabb> BoxAround(const Vec3& center) {
            return Aabb{center - Vec3{0.5f, 0.5f, 0.5f}, center + Vec3{0.5f, 0.5f, 0.5f}};
        }

        bool IsInDepthOf(const ShadowCascades& cascades, const Vec3& point) {
            const float depth = cascades.base.TransformPoint(point).z;
            return depth >= 0.0f && depth <= 1.0f;
        }

    }  // namespace

    TEST(ShadowCascadesTest, AShadowWithoutCascadesGetsNoneAndTooManyAreCut) {
        EXPECT_EQ(Fit(MakeCamera(), MakeShadow(0)).count, 0u);
        EXPECT_EQ(Fit(MakeCamera(), MakeShadow(9)).count, kMaxShadowCascades);
    }

    TEST(ShadowCascadesTest, TheViewUpToTheDistanceIsCoveredNearestCascadeFirst) {
        const Camera3D camera = MakeCamera();
        for (uint32_t count = 1; count <= kMaxShadowCascades; ++count) {
            const DirectionalShadow shadow = MakeShadow(count);
            const ShadowCascades cascades = Fit(camera, shadow);
            for (int step = 0; step <= kDepthSteps; ++step) {
                const float depth = camera.nearPlane + (shadow.distance - camera.nearPlane) * static_cast<float>(step) / static_cast<float>(kDepthSteps);
                for (const Vec2 ndc : {Vec2{-1.0f, -1.0f}, Vec2{1.0f, -1.0f}, Vec2{-1.0f, 1.0f}, Vec2{1.0f, 1.0f}, Vec2{0.0f, 0.0f}}) {
                    EXPECT_GE(CascadeOf(cascades, ViewPoint(camera, ndc, depth)), 0) << count << " cascades, depth " << depth << " at " << ndc.x << " " << ndc.y;
                }
            }
            EXPECT_EQ(CascadeOf(cascades, ViewPoint(camera, {}, camera.nearPlane)), 0);
            for (uint32_t i = 1; i < cascades.count; ++i) {
                EXPECT_LT(cascades.sampling[i].x, cascades.sampling[i - 1].x) << "cascade " << i << " is no coarser than the one before";
            }
        }
    }

    TEST(ShadowCascadesTest, AMovedCameraMovesEachCascadeByWholeTexels) {
        const Camera3D camera = MakeCamera();
        const ShadowCascades before = Fit(camera, MakeShadow());
        for (const Vec3 move : {Vec3{0.0137f, 0.0f, 0.0f}, Vec3{1.234f, -0.5f, 2.71f}, Vec3{-17.3f, 4.1f, 9.9f}}) {
            Camera3D moved = camera;
            moved.position = camera.position + move;
            moved.target = camera.target + move;
            const ShadowCascades after = Fit(moved, MakeShadow());
            for (uint32_t i = 0; i < before.count; ++i) {
                EXPECT_EQ(after.sampling[i].x, before.sampling[i].x);
                // The offset is in clip space units, of which the map is two
                const float texelsAcross = (after.sampling[i].y - before.sampling[i].y) * kResolution * 0.5f;
                const float texelsUp = (after.sampling[i].z - before.sampling[i].z) * kResolution * 0.5f;
                EXPECT_NEAR(texelsAcross, std::round(texelsAcross), kTexelTolerance) << "cascade " << i;
                EXPECT_NEAR(texelsUp, std::round(texelsUp), kTexelTolerance) << "cascade " << i;
            }
        }
    }

    TEST(ShadowCascadesTest, ATurnedCameraKeepsTheSizeOfEachCascade) {
        const Camera3D camera = MakeCamera();
        const ShadowCascades before = Fit(camera, MakeShadow());
        for (const Vec3 target : {Vec3{20.0f, 6.0f, 11.0f}, Vec3{3.0f, 2.0f, 30.0f}, Vec3{-4.0f, 11.0f, 7.0f}}) {
            Camera3D turned = camera;
            turned.target = target;
            const ShadowCascades after = Fit(turned, MakeShadow());
            for (uint32_t i = 0; i < before.count; ++i) {
                EXPECT_EQ(after.sampling[i].x, before.sampling[i].x) << "cascade " << i;
            }
        }
    }

    TEST(ShadowCascadesTest, ACasterTowardTheLightIsInTheDepthRangeWhenItLiesOverACascade) {
        const Camera3D camera = MakeCamera();
        const Vec3 down{0.0f, -1.0f, 0.0f};
        const Vec3 high{camera.target.x, 500.0f, camera.target.z};
        const Array<Optional<Aabb>, 1> over{BoxAround(high)};
        const ShadowCascades cascades = Fit(camera, MakeShadow(), down, {over.data(), over.size()});
        EXPECT_TRUE(IsInDepthOf(cascades, high));
        EXPECT_TRUE(IsInDepthOf(cascades, ViewPoint(camera, {}, MakeShadow().distance)));

        // Its shadow misses every cascade, so it must not cost them depth precision
        const Array<Optional<Aabb>, 1> aside{BoxAround(high + Vec3{5000.0f, 0.0f, 0.0f})};
        EXPECT_EQ(Fit(camera, MakeShadow(), down, {aside.data(), aside.size()}).base, Fit(camera, MakeShadow(), down).base);
    }

    TEST(ShadowCascadesTest, ACasterOfNoKnownPlaceIsAllowedForTowardTheLight) {
        const Camera3D camera = MakeCamera();
        const Array<Optional<Aabb>, 1> unknown{std::nullopt};
        const ShadowCascades cascades = Fit(camera, MakeShadow(), {0.0f, -1.0f, 0.0f}, {unknown.data(), unknown.size()});
        EXPECT_TRUE(IsInDepthOf(cascades, camera.target + Vec3{0.0f, 60.0f, 0.0f}));
    }

    TEST(ShadowCascadesTest, TheSamplingDataAgreesWithTheMatrixOfTheDepthPass) {
        const ShadowCascades cascades = Fit(MakeCamera(), MakeShadow());
        const Vec3 point{2.5f, -1.0f, 3.25f};
        const Vec3 base = cascades.base.TransformPoint(point);
        for (uint32_t i = 0; i < cascades.count; ++i) {
            const Vec3 drawn = cascades.viewProjections[i].TransformPoint(point);
            EXPECT_NEAR(base.x * cascades.sampling[i].x + cascades.sampling[i].y, drawn.x, 1e-4f);
            EXPECT_NEAR(base.y * cascades.sampling[i].x + cascades.sampling[i].z, drawn.y, 1e-4f);
            EXPECT_NEAR(base.z, drawn.z, 1e-5f);
        }
    }

    TEST(ShadowCascadesTest, TheBiasGrowsWithTheTexelAndIsNeverUnderTheReachOfTheFilter) {
        for (const float asked : {0.0f, 1.0f}) {
            DirectionalShadow shadow = MakeShadow();
            shadow.bias = asked;
            const ShadowCascades cascades = Fit(MakeCamera(), shadow);
            // A side of 2 / scale world units over the texels of the map
            const float nearestTexel = 2.0f / (cascades.sampling[0].x * kResolution);
            const float nearest = std::max(asked, kShadowFilterReachTexels * nearestTexel);
            for (uint32_t i = 0; i < cascades.count; ++i) {
                const float grown = nearest * cascades.sampling[0].x / cascades.sampling[i].x;
                EXPECT_NEAR(cascades.sampling[i].w * DepthRange(cascades), grown, grown * 1e-3f) << "cascade " << i << ", bias " << asked;
            }
        }
    }

    TEST(ShadowCascadesTest, ADistancePastTheFarPlaneIsCutToIt) {
        Camera3D camera = MakeCamera();
        camera.farPlane = 30.0f;
        DirectionalShadow shadow = MakeShadow();
        shadow.distance = camera.farPlane;
        const ShadowCascades atFar = Fit(camera, shadow);
        shadow.distance = 500.0f;
        const ShadowCascades past = Fit(camera, shadow);
        EXPECT_EQ(past.base, atFar.base);
        EXPECT_EQ(past.viewProjections, atFar.viewProjections);
    }

}  // namespace BECore::Tests
