#include <BECore/Renderer/Render3D/InstanceSetDraws.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kPerGroup = 4;
        constexpr float kAspect = 4.0f / 3.0f;
        // Against the camera of a Camera3D, which looks from (0, 0, 5) at the origin
        constexpr Vec3 kAtTheOrigin{};
        constexpr Vec3 kAboveThePicture{0.0f, 6.0f, 0.0f};
        constexpr Vec3 kFarAside{100.0f, 0.0f, 0.0f};
        // The box of a group here is past the right edge of the picture and of the light's box of the fixture, its nearest point 6.7 from the camera
        constexpr Vec3 kPastTheEdge{5.5f, 0.0f, 0.0f};
        constexpr float kSway = 3.5f;
        constexpr float kShortShadowDistance = 5.5f;

        InstanceGroup GroupAt(const Vec3& center, uint32_t first = 0, float phase = 0.0f) {
            const Vec3 half{0.5f, 0.5f, 0.5f};
            return InstanceGroup{Aabb{center - half, center + half}, first, kPerGroup, phase};
        }

        /// A set of cubes, whose groups a case places
        struct SetFixture {
            SetFixture() : device(New<RecordingGpuDevice>()) {
                cube = Mesh::Create(*device, MakeUnitCube());
                buffer = device->CreateBuffer({BufferUsage::Vertex, 64 * sizeof(InstanceData), {}}, {});
                set.mesh = cube.Get();
                set.instances = buffer.Get();
                set.shadowDistance = 100.0f;
            }

            void Place(std::initializer_list<Vec3> places) {
                groups.clear();
                for (const Vec3& place : places) {
                    groups.push_back(GroupAt(place, static_cast<uint32_t>(groups.size()) * kPerGroup));
                }
                set.groups = {groups.data(), groups.size()};
            }

            InstanceSetDraws::View View(bool shadow) const {
                InstanceSetDraws::View view;
                view.cameraPosition = camera.position;
                view.tanHalfFovY = std::tan(camera.fovYRadians * 0.5f);
                view.camera = Frustum::FromViewProjection(Renderer3D::ViewProjection(camera, kAspect));
                view.light = {light.data(), light.size()};
                view.shadow = shadow;
                return view;
            }

            /// The box of a shadow of side 2 * radius around @p center
            static Frustum LightBox(const Vec3& center, float radius) {
                DirectionalLight light;
                light.direction = Vec3{0.0f, -1.0f, 0.0f};
                return Frustum::FromViewProjection(Renderer3D::LightViewProjection(light, DirectionalShadow{.center = center, .radius = radius}));
            }

            Span<const InstanceSet> Sets() const {
                return {&set, 1};
            }

            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<IGpuBuffer> buffer;
            Camera3D camera;
            Vector<Frustum> light{LightBox(Vec3{}, 2.0f)};
            Vector<InstanceGroup> groups;
            InstanceSet set;
            InstanceSetDraws draws;
        };

        // With the tangent 1 and the radius 1 a screen size s is the distance 1 / s: the near border of a copy of size 1 is 10, the far one 20
        constexpr LodFade kBetween{.radius = 1.0f, .nearScreenSize = 0.1f, .farScreenSize = 0.05f};

        /// The groups of @p set drawn when each is the one point at a distance of @p distances from the camera, straight ahead
        Vector<float> DrawnAt(SetFixture& f, std::initializer_list<float> distances, float minSize, float maxSize) {
            f.groups.clear();
            for (const float distance : distances) {
                const Vec3 place = f.camera.position - Vec3{0.0f, 0.0f, distance};
                f.groups.push_back(InstanceGroup{Aabb{place, place}, static_cast<uint32_t>(f.groups.size()) * kPerGroup, kPerGroup, 0.0f, 0.0f, minSize, maxSize});
            }
            f.set.groups = {f.groups.data(), f.groups.size()};
            InstanceSetDraws::View view = f.View(false);
            view.tanHalfFovY = 1.0f;
            view.camera.reset();
            f.draws.Build(f.Sets(), view);
            Vector<float> drawn;
            for (const InstanceSetDraw& draw : f.draws.LitDraws()) {
                drawn.push_back(*(distances.begin() + draw.firstInstance / kPerGroup));
            }
            return drawn;
        }

        Vector<uint32_t> Firsts(Span<const InstanceSetDraw> draws) {
            Vector<uint32_t> firsts;
            for (const InstanceSetDraw& draw : draws) {
                firsts.push_back(draw.firstInstance);
            }
            return firsts;
        }

    }  // namespace

    TEST(InstanceSetDrawsTest, AGroupThatSwaysIsCulledByItsBoxWithTheReachOfTheWind) {
        SetFixture f;
        f.Place({kPastTheEdge});
        f.groups[0].sway = kSway;
        f.set.shadowDistance = kShortShadowDistance;
        InstanceSetDraws::View view = f.View(true);

        f.draws.Build(f.Sets(), view);
        EXPECT_TRUE(f.draws.LitDraws().empty());
        EXPECT_TRUE(f.draws.ShadowDraws().empty());
        EXPECT_FALSE(f.draws.Bindings()[0].sways);
        Vector<Optional<Aabb>> casters;
        InstanceSetDraws::AppendCasterBounds(f.Sets(), view, casters);
        EXPECT_TRUE(casters.empty());

        view.windFactor = 1.0f;
        f.draws.Build(f.Sets(), view);
        EXPECT_EQ(f.draws.LitDraws().size(), 1u);
        EXPECT_EQ(f.draws.ShadowDraws().size(), 1u);
        EXPECT_TRUE(f.draws.Bindings()[0].sways);
        InstanceSetDraws::AppendCasterBounds(f.Sets(), view, casters);
        ASSERT_EQ(casters.size(), 1u);
        ASSERT_TRUE(casters[0]);
        EXPECT_FLOAT_EQ(casters[0]->min.x, f.groups[0].bounds.min.x - kSway);
        EXPECT_FLOAT_EQ(casters[0]->max.z, f.groups[0].bounds.max.z + kSway);
        EXPECT_FLOAT_EQ(casters[0]->max.y, f.groups[0].bounds.max.y);
    }

    TEST(InstanceSetDrawsTest, AGroupIsCulledWholeByTheViewAndByEveryFrustumOfTheShadowMap) {
        SetFixture f;
        // The second cascade alone holds what is above the picture
        f.light.push_back(SetFixture::LightBox(kAboveThePicture, 2.0f));
        f.Place({kAtTheOrigin, kAboveThePicture, kFarAside});

        f.draws.Build(f.Sets(), f.View(true));

        EXPECT_EQ(Firsts(f.draws.LitDraws()), Vector<uint32_t>{0u});
        EXPECT_EQ(Firsts(f.draws.ShadowDraws()), (Vector<uint32_t>{0u, kPerGroup}));
        EXPECT_EQ(f.draws.DrawnInstances(), kPerGroup);
        EXPECT_EQ(f.draws.CulledInstances(), 2 * kPerGroup);
        EXPECT_EQ(f.draws.CulledShadowInstances(), kPerGroup);
    }

    TEST(InstanceSetDrawsTest, AGroupCastsOnlyWhenItsNearestPointIsWithinTheShadowDistance) {
        SetFixture f;
        f.Place({kAtTheOrigin});
        const float nearest = f.camera.position.z - 0.5f;

        f.set.shadowDistance = nearest + 0.1f;
        f.draws.Build(f.Sets(), f.View(true));
        EXPECT_EQ(f.draws.ShadowDraws().size(), 1u);

        for (const float distance : {nearest - 0.1f, 0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()}) {
            SCOPED_TRACE(distance);
            f.set.shadowDistance = distance;
            f.draws.Build(f.Sets(), f.View(true));
            EXPECT_TRUE(f.draws.ShadowDraws().empty());
            EXPECT_EQ(f.draws.CulledShadowInstances(), kPerGroup);
            EXPECT_EQ(f.draws.LitDraws().size(), 1u);
            Vector<Optional<Aabb>> casters;
            InstanceSetDraws::AppendCasterBounds(f.Sets(), f.View(true), casters);
            EXPECT_TRUE(casters.empty());
        }

        f.draws.Build(f.Sets(), f.View(false));
        EXPECT_EQ(f.draws.CulledShadowInstances(), 0u) << "there is no shadow map to be left out of";
    }

    TEST(InstanceSetDrawsTest, WithoutCullingEveryGroupIsDrawnAndTheShadowDistanceStillHolds) {
        SetFixture f;
        f.Place({kAtTheOrigin, kFarAside});
        f.set.shadowDistance = 10.0f;
        InstanceSetDraws::View view = f.View(true);
        view.camera.reset();

        f.draws.Build(f.Sets(), view);

        EXPECT_EQ(f.draws.LitDraws().size(), 2u);
        EXPECT_EQ(Firsts(f.draws.ShadowDraws()), Vector<uint32_t>{0u});
        EXPECT_EQ(f.draws.CulledInstances(), 0u);
        EXPECT_EQ(f.draws.CulledShadowInstances(), kPerGroup);
    }

    TEST(InstanceSetDrawsTest, WhatADensityDrawsIsDrawnAtEveryHigherOne) {
        constexpr uint32_t kCount = 7;
        constexpr int kSteps = 100;
        for (const float phase : {0.0f, 0.3f, 0.999999f}) {
            SCOPED_TRACE(phase);
            const InstanceGroup group{{}, 0, kCount, phase};
            uint32_t drawn = 0;
            for (int step = 0; step <= kSteps; ++step) {
                const uint32_t now = InstanceSetDraws::DrawnCount(group, static_cast<float>(step) / static_cast<float>(kSteps));
                EXPECT_GE(now, drawn);
                drawn = now;
            }
            EXPECT_EQ(InstanceSetDraws::DrawnCount(group, 0.0f), 0u);
            EXPECT_EQ(InstanceSetDraws::DrawnCount(group, -1.0f), 0u);
            EXPECT_EQ(InstanceSetDraws::DrawnCount(group, 1.0f), kCount);
            EXPECT_EQ(InstanceSetDraws::DrawnCount(group, 2.0f), kCount);
            EXPECT_EQ(InstanceSetDraws::DrawnCount(group, std::numeric_limits<float>::quiet_NaN()), kCount);
        }
        // Half of one instance: the phase says which groups have it
        EXPECT_EQ(InstanceSetDraws::DrawnCount({{}, 0, 1, 0.25f}, 0.5f), 0u);
        EXPECT_EQ(InstanceSetDraws::DrawnCount({{}, 0, 1, 0.75f}, 0.5f), 1u);
    }

    TEST(InstanceSetDrawsTest, AThinnedGroupDrawsItsFirstInstancesAndAnEmptyOneNothing) {
        SetFixture f;
        f.Place({kAtTheOrigin, kFarAside});
        f.set.density = 0.5f;
        f.draws.Build(f.Sets(), f.View(false));
        ASSERT_EQ(f.draws.LitDraws().size(), 1u);
        EXPECT_EQ(f.draws.LitDraws()[0].instanceCount, kPerGroup / 2);
        EXPECT_EQ(f.draws.CulledInstances(), kPerGroup / 2) << "what the density leaves out is counted nowhere";

        f.set.density = 0.0f;
        f.draws.Build(f.Sets(), f.View(true));
        EXPECT_TRUE(f.draws.LitDraws().empty());
        EXPECT_TRUE(f.draws.ShadowDraws().empty());
        EXPECT_EQ(f.draws.CulledInstances(), 0u);
        EXPECT_EQ(f.draws.CulledShadowInstances(), 0u);
    }

    TEST(InstanceSetDrawsTest, ASetThatCannotBeDrawnHasNoDrawAndNoCount) {
        SetFixture f;
        f.Place({kFarAside});
        Vector<InstanceSet> sets(3, f.set);
        sets[0].mesh = nullptr;
        sets[1].instances = nullptr;
        sets[2].groups = {};

        f.draws.Build({sets.data(), sets.size()}, f.View(true));

        EXPECT_EQ(f.draws.Bindings().size(), sets.size());
        EXPECT_TRUE(f.draws.LitDraws().empty());
        EXPECT_TRUE(f.draws.ShadowDraws().empty());
        EXPECT_EQ(f.draws.CulledInstances(), 0u);
        EXPECT_EQ(f.draws.CulledShadowInstances(), 0u);
    }

    TEST(InstanceSetDrawsTest, AFadingSetDrawsAGroupOnlyWhereACopyOfItsSizesMayKeepAPixel) {
        SetFixture f;
        f.set.fade = kBetween;

        // The bands are 9 to 11 and 18 to 22, times the size of a copy
        EXPECT_EQ(DrawnAt(f, {8.9f, 9.1f, 15.0f, 21.9f, 22.1f}, 1.0f, 1.0f), (Vector<float>{9.1f, 15.0f, 21.9f}));
        EXPECT_EQ(DrawnAt(f, {4.4f, 4.6f, 10.9f, 11.1f}, 0.5f, 0.5f), (Vector<float>{4.6f, 10.9f}));
        EXPECT_EQ(DrawnAt(f, {17.9f, 18.1f, 43.9f, 44.1f}, 2.0f, 2.0f), (Vector<float>{18.1f, 43.9f}));
        // A group of copies of several sizes is drawn where any of them may be
        EXPECT_EQ(DrawnAt(f, {4.4f, 4.6f, 43.9f, 44.1f}, 0.5f, 2.0f), (Vector<float>{4.6f, 43.9f}));

        EXPECT_EQ(f.draws.DrawnInstances(), 2 * kPerGroup);
        EXPECT_EQ(f.draws.CulledInstances(), 0u) << "what is out of the range is counted nowhere";
        ASSERT_EQ(f.draws.LitDraws().size(), 2u);
        EXPECT_FLOAT_EQ(f.draws.LitDraws()[0].fade.nearBorder, 10.0f);
        EXPECT_FLOAT_EQ(f.draws.LitDraws()[0].fade.farBorder, 20.0f);
        EXPECT_TRUE(f.draws.Bindings()[0].fades);
        EXPECT_TRUE(f.draws.Bindings()[0].surface);
    }

    TEST(InstanceSetDrawsTest, ABoxThatReachesIntoTheRangeIsDrawn) {
        SetFixture f;
        f.set.fade = kBetween;
        f.set.groups = {};
        // From 5 to 15 in front of the camera: its near end is below the range, its far one in it
        const Vec3 near = f.camera.position - Vec3{0.0f, 0.0f, 5.0f};
        const Vec3 far = f.camera.position - Vec3{0.0f, 0.0f, 15.0f};
        f.groups = {InstanceGroup{Aabb{far, near}, 0, kPerGroup}};
        f.set.groups = {f.groups.data(), f.groups.size()};
        InstanceSetDraws::View view = f.View(false);
        view.tanHalfFovY = 1.0f;

        f.draws.Build(f.Sets(), view);

        EXPECT_EQ(f.draws.LitDraws().size(), 1u);
    }

    TEST(InstanceSetDrawsTest, TheDrawDistanceLeavesOutTheGroupsPastIt) {
        SetFixture f;
        f.set.fade = LodFade{.drawDistance = 30.0f};

        EXPECT_EQ(DrawnAt(f, {0.0f, 29.0f, 31.0f}, 1.0f, 1.0f), (Vector<float>{0.0f, 29.0f}));
        // It is the same for every size
        EXPECT_EQ(DrawnAt(f, {29.0f, 31.0f}, 3.0f, 3.0f), (Vector<float>{29.0f}));
    }

    TEST(InstanceSetDrawsTest, AGroupOutOfTheRangeCastsNoShadow) {
        SetFixture f;
        f.set.fade = kBetween;
        f.light = {SetFixture::LightBox(Vec3{}, 100.0f)};
        const Vec3 near = f.camera.position - Vec3{0.0f, 0.0f, 5.0f};
        const Vec3 between = f.camera.position - Vec3{0.0f, 0.0f, 15.0f};
        f.groups = {InstanceGroup{Aabb{near, near}, 0, kPerGroup}, InstanceGroup{Aabb{between, between}, kPerGroup, kPerGroup}};
        f.set.groups = {f.groups.data(), f.groups.size()};
        InstanceSetDraws::View view = f.View(true);
        view.tanHalfFovY = 1.0f;

        f.draws.Build(f.Sets(), view);

        EXPECT_EQ(Firsts(f.draws.ShadowDraws()), Vector<uint32_t>{kPerGroup});
        EXPECT_EQ(f.draws.CulledShadowInstances(), 0u);
        Vector<Optional<Aabb>> casters;
        InstanceSetDraws::AppendCasterBounds(f.Sets(), view, casters);
        ASSERT_EQ(casters.size(), 1u);
        EXPECT_FLOAT_EQ(casters[0]->min.z, between.z);

        // The shadow distance holds on top of the range
        f.set.shadowDistance = 12.0f;
        f.draws.Build(f.Sets(), view);
        EXPECT_TRUE(f.draws.ShadowDraws().empty());
        EXPECT_EQ(f.draws.CulledShadowInstances(), kPerGroup);
    }

    TEST(InstanceSetDrawsTest, ASetWithoutAFadeDrawsEveryGroupWholeAndIsBoundAsItsMaterialSays) {
        SetFixture f;
        EXPECT_EQ(DrawnAt(f, {0.0f, 8.0f, 50.0f}, 0.5f, 2.0f), (Vector<float>{0.0f, 8.0f, 50.0f}));
        EXPECT_FALSE(f.draws.Bindings()[0].fades);
        EXPECT_FALSE(f.draws.Bindings()[0].surface);
    }

    TEST(InstanceSetDrawsTest, ABuildOfNoMoreThanTheOneBeforeAllocatesNothing) {
        SetFixture f;
        f.Place({kAtTheOrigin, kFarAside});
        f.set.fade = LodFade{.drawDistance = 1000.0f};
        f.draws.Build(f.Sets(), f.View(true));
        const InstanceSetDraws::View view = f.View(true);

        ExpectNoAllocations([&] { f.draws.Build(f.Sets(), view); });
    }

}  // namespace BECore::Tests
