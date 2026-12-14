#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/LocalLightSelection.h>
#include <Common/AllocCheck.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr float kTolerance = 0.0001f;
        constexpr Vec3 kEye{0.0f, 0.0f, 10.0f};

        /// The camera at kEye, looking down -Z at the origin
        Frustum View() {
            Camera3D camera;
            camera.position = kEye;
            return Frustum::FromViewProjection(camera.ProjectionMatrix(1.0f) * camera.ViewMatrix());
        }

        LocalLight Lamp(const Vec3& position, float range = 5.0f, float intensity = 1.0f) {
            LocalLight light;
            light.position = position;
            light.range = range;
            light.intensity = intensity;
            return light;
        }

        LocalLight Spot(float innerAngle, float outerAngle) {
            LocalLight light = Lamp({});
            light.cone = SpotCone{{0.0f, -2.0f, 0.0f}, innerAngle, outerAngle};
            return light;
        }

        /// The places of the lamps along x, which names them in these tests
        Vector<float> Places(const LocalLightSelection& selection) {
            Vector<float> places;
            for (const LocalLightData& light : selection.PictureLights()) {
                places.push_back(light.positionRange.x);
            }
            return places;
        }

        Vector<uint32_t> Indices(const ObjectLights& lights) {
            Vector<uint32_t> indices;
            for (uint32_t i = 0; i < lights.count; ++i) {
                indices.push_back(UnpackLightIndex(lights.indices, i));
            }
            return indices;
        }

        void Choose(LocalLightSelection& selection, const Vector<LocalLight>& lights) {
            selection.ChoosePicture({lights.data(), lights.size()}, View(), kEye);
        }

        /// The share a spot of @p light gives at @p angle from its axis
        float ConeAt(const LocalLight& light, float angle) {
            const LocalLightData data = ToLocalLightData(light);
            return SpotFactor(std::cos(angle), data.axisScale.w, data.colorOffset.w);
        }

    }  // namespace

    TEST(LocalLightSelectionTest, ALightWithNothingToGiveOrOutOfViewIsLeftOut) {
        Vector<LocalLight> lights{Lamp({1.0f, 0.0f, 0.0f}),         Lamp({2.0f, 0.0f, 30.0f}, 5.0f),  // behind the camera
                                  Lamp({3.0f, 0.0f, 30.0f}, 25.0f),                                   // behind it, and reaching into the view
                                  Lamp({4.0f, 0.0f, 0.0f}, 0.0f),   Lamp({5.0f, 0.0f, 0.0f}, 5.0f, 0.0f), Lamp({6.0f, 0.0f, 0.0f})};
        lights.push_back(Lamp({7.0f, 0.0f, 0.0f}));
        lights.back().color = {0, 0, 0, 255};

        LocalLightSelection selection;
        Choose(selection, lights);

        EXPECT_EQ(Places(selection), (Vector<float>{1.0f, 3.0f, 6.0f}));
        EXPECT_EQ(selection.DroppedLights(), 0u);
    }

    TEST(LocalLightSelectionTest, OverThePictureCapTheNearestStayThenTheBrighterInListOrder) {
        Vector<LocalLight> lights;
        // The first two are farther than the rest, the third is as near as the rest and dimmer
        lights.push_back(Lamp({0.0f, 0.0f, -20.0f}, 1.0f));
        lights.push_back(Lamp({0.001f, 0.0f, -10.0f}, 1.0f));
        lights.push_back(Lamp({0.002f, 0.0f, 0.0f}, 20.0f, 0.5f));
        for (uint32_t i = 0; i < kMaxLocalLights; ++i) {
            lights.push_back(Lamp({0.01f * static_cast<float>(i + 1), 0.0f, 0.0f}, 20.0f));
        }

        LocalLightSelection selection;
        Choose(selection, lights);

        Vector<float> expected;
        for (uint32_t i = 0; i < kMaxLocalLights; ++i) {
            expected.push_back(0.01f * static_cast<float>(i + 1));
        }
        EXPECT_EQ(Places(selection), expected);
        EXPECT_EQ(selection.DroppedLights(), 3u);

        lights.erase(lights.begin() + 3, lights.begin() + 5);
        Choose(selection, lights);
        EXPECT_EQ(Places(selection)[0], 0.001f) << "the nearer of the far two has a place now";
        EXPECT_EQ(Places(selection)[1], 0.002f);
        EXPECT_EQ(selection.DroppedLights(), 1u);
    }

    TEST(LocalLightSelectionTest, AnObjectTakesTheLightsWhoseRangeReachesItsBox) {
        LocalLightSelection selection;
        Choose(selection, {Lamp({-4.0f, 0.0f, 0.0f}, 3.5f), Lamp({4.0f, 0.0f, 0.0f}, 2.5f), Lamp({0.0f, 3.0f, 0.0f}, 2.5f)});

        const ObjectLights lights = selection.ChooseForBox({{-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}});

        EXPECT_EQ(Indices(lights), (Vector<uint32_t>{0, 2})) << "the second ends 3 units short of the box";
        EXPECT_EQ(selection.LimitedObjects(), 0u);
    }

    TEST(LocalLightSelectionTest, OverTheObjectCapThoseThatGiveTheMostStay) {
        Vector<LocalLight> lights;
        // Ten lamps at one place: the third and the sixth are the dimmest
        for (uint32_t i = 0; i < kMaxLightsPerObject + 2; ++i) {
            lights.push_back(Lamp({0.0f, 2.0f, 0.0f}, 10.0f, i == 2 || i == 5 ? 0.5f : 1.0f));
        }
        LocalLightSelection selection;
        Choose(selection, lights);
        const Aabb box{{-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}};

        EXPECT_EQ(Indices(selection.ChooseForBox(box)), (Vector<uint32_t>{0, 1, 3, 4, 6, 7, 8, 9}));
        EXPECT_EQ(Indices(selection.ChooseForBox(box)), (Vector<uint32_t>{0, 1, 3, 4, 6, 7, 8, 9}));
        EXPECT_EQ(selection.LimitedObjects(), 2u);

        // Equal gifts: the earlier stay
        for (LocalLight& light : lights) {
            light.intensity = 1.0f;
        }
        Choose(selection, lights);
        EXPECT_EQ(Indices(selection.ChooseForBox(box)), (Vector<uint32_t>{0, 1, 2, 3, 4, 5, 6, 7}));
        EXPECT_EQ(selection.LimitedObjects(), 1u) << "a new picture counts from nothing";
    }

    TEST(LocalLightSelectionTest, AnObjectWithoutABoxMayTakeAnyLightOfThePicture) {
        Vector<LocalLight> lights;
        for (uint32_t i = 0; i < kMaxLightsPerObject + 1; ++i) {
            lights.push_back(Lamp({static_cast<float>(i) * 0.5f, 0.0f, 0.0f}, 5.0f));
        }
        LocalLightSelection selection;
        Choose(selection, lights);

        // Measured at the last lamp, the first is the farthest and gives nothing there
        EXPECT_EQ(Indices(selection.ChooseAt({4.0f, 0.0f, 0.0f})), (Vector<uint32_t>{1, 2, 3, 4, 5, 6, 7, 8}));

        lights.resize(2);
        Choose(selection, lights);
        EXPECT_EQ(Indices(selection.ChooseAt({100.0f, 0.0f, 0.0f})), (Vector<uint32_t>{0, 1}));
    }

    TEST(LocalLightSelectionTest, TheIndicesOfAnObjectSurviveThePacking) {
        const Array<uint8_t, kMaxLightsPerObject> indices{31, 0, 1, 30, 29, 28, 0, 31};
        for (uint32_t count = 0; count <= kMaxLightsPerObject; ++count) {
            SCOPED_TRACE(count);
            const ObjectLights lights = PackObjectLights({indices.data(), count});
            EXPECT_EQ(Indices(lights), (Vector<uint32_t>{indices.begin(), indices.begin() + count}));
        }
    }

    TEST(LocalLightSelectionTest, TheFalloffIsInverseSquareAndEndsAtTheRange) {
        constexpr float kRange = 4.0f;
        constexpr float kInverse = 1.0f / (kRange * kRange);
        EXPECT_FLOAT_EQ(LocalLightFalloff(0.0f, kInverse), 1.0f / (kLightMinDistance * kLightMinDistance));
        // Half the range: the window is (1 - 1/16)^2, over a squared distance of 4
        EXPECT_FLOAT_EQ(LocalLightFalloff(4.0f, kInverse), 0.9375f * 0.9375f / 4.0f);
        EXPECT_EQ(LocalLightFalloff(kRange * kRange, kInverse), 0.0f);
        EXPECT_EQ(LocalLightFalloff(4.0f * kRange * kRange, kInverse), 0.0f);
    }

    TEST(LocalLightSelectionTest, ASpotIsFullInsideTheInnerAngleAndDarkOutsideTheOuter) {
        const LocalLight spot = Spot(kPi / 3.0f, kPi / 2.0f);  // half angles of 30 and 45 degrees
        const float cosInner = std::cos(kPi / 6.0f);
        const float cosOuter = std::cos(kPi / 4.0f);

        EXPECT_NEAR(ConeAt(spot, 0.0f), 1.0f, kTolerance);
        EXPECT_NEAR(ConeAt(spot, kPi / 6.0f), 1.0f, kTolerance);
        const float between = (std::cos(0.65f) - cosOuter) / (cosInner - cosOuter);
        EXPECT_NEAR(ConeAt(spot, 0.65f), between * between, kTolerance);
        EXPECT_NEAR(ConeAt(spot, kPi / 4.0f), 0.0f, kTolerance);
        EXPECT_EQ(ConeAt(spot, kPi / 2.0f), 0.0f);

        const LocalLightData data = ToLocalLightData(spot);
        EXPECT_EQ(data.axisScale.XYZ(), (Vec3{0.0f, -1.0f, 0.0f})) << "the axis is unit";
    }

    TEST(LocalLightSelectionTest, AnInnerAngleNotBelowTheOuterMakesAHardEdge) {
        for (const float inner : {kPi / 2.0f, kPi}) {
            SCOPED_TRACE(inner);
            const LocalLight spot = Spot(inner, kPi / 2.0f);
            EXPECT_EQ(ConeAt(spot, kPi / 4.0f - 0.01f), 1.0f);
            EXPECT_EQ(ConeAt(spot, kPi / 4.0f + 0.01f), 0.0f);
        }
    }

    TEST(LocalLightSelectionTest, APointLightShinesToEverySide) {
        const LocalLight light = Lamp({1.0f, 2.0f, 3.0f}, 2.0f, 3.0f);
        EXPECT_EQ(ConeAt(light, 0.0f), 1.0f);
        EXPECT_EQ(ConeAt(light, kPi), 1.0f);

        const LocalLightData data = ToLocalLightData(light);
        EXPECT_EQ(data.positionRange, (Vec4{1.0f, 2.0f, 3.0f, 0.25f}));
        EXPECT_EQ(data.colorOffset.XYZ(), (Vec3{3.0f, 3.0f, 3.0f}));
    }

    TEST(LocalLightSelectionTest, ChoosingAgainOverTheSameSizesAllocatesNothing) {
        const Vector<LocalLight> lights(kMaxLocalLights + 4, Lamp({}, 20.0f));
        LocalLightSelection selection;
        Choose(selection, lights);
        const Frustum view = View();

        ExpectNoAllocations([&] {
            selection.ChoosePicture({lights.data(), lights.size()}, view, kEye);
            (void)selection.ChooseForBox({{-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}});
            (void)selection.ChooseAt({});
        });
    }

}  // namespace BECore::Tests
