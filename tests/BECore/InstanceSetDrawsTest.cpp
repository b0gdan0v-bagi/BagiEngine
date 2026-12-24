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
        InstanceSetDraws::AppendCasterBounds(f.Sets(), f.camera.position, 0.0f, casters);
        EXPECT_TRUE(casters.empty());

        view.windFactor = 1.0f;
        f.draws.Build(f.Sets(), view);
        EXPECT_EQ(f.draws.LitDraws().size(), 1u);
        EXPECT_EQ(f.draws.ShadowDraws().size(), 1u);
        EXPECT_TRUE(f.draws.Bindings()[0].sways);
        InstanceSetDraws::AppendCasterBounds(f.Sets(), f.camera.position, 1.0f, casters);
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
            InstanceSetDraws::AppendCasterBounds(f.Sets(), f.camera.position, 0.0f, casters);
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

    TEST(InstanceSetDrawsTest, ABuildOfNoMoreThanTheOneBeforeAllocatesNothing) {
        SetFixture f;
        f.Place({kAtTheOrigin, kFarAside});
        f.draws.Build(f.Sets(), f.View(true));
        const InstanceSetDraws::View view = f.View(true);

        ExpectNoAllocations([&] { f.draws.Build(f.Sets(), view); });
    }

}  // namespace BECore::Tests
