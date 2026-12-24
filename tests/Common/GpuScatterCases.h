#pragma once

// The pictures of the instance sets (Scene3D::instanceSets) that Renderer3D draws from a buffer of the device. The tests of the backends call
// them, as those of GpuShadowCases.h: every case takes a started backend with a back buffer of GpuShadow::kSceneWidth x kSceneHeight.

#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <Common/GpuInstancingCases.h>
#include <Common/GpuShadowCases.h>
#include <algorithm>

namespace BECore::Tests::GpuScatter {

    inline constexpr float kHalf = 0.3f;    // of a copy, which is a cube
    inline constexpr float kHeight = 1.0f;  // of its middle above the floor: under a light straight down the middle of its shadow shows past it
    inline constexpr float kEveryDistance = 100.0f;
    inline constexpr uint32_t kRectMargin = 2;  // pixels, past the reach of the shadow filter

    inline const Color kFirstTint{240, 150, 110, 255};
    inline const Color kSecondTint{110, 150, 240, 255};

    /// Copies of one cube in a buffer of the device, a group per list of places, as whoever owns an InstanceSet writes them; @p fading gives each
    /// what a set with a LodFade reads, its place as the root
    struct Copies {
        Copies(IGpuDevice& device, Mesh& cube, const Color& color, const Vector<Vector<Vec3>>& places, bool fading = false) : mesh(&cube), tint(color) {
            const Vec3 half{kHalf, kHalf, kHalf};
            Vector<InstanceData> data;
            for (const Vector<Vec3>& group : places) {
                Aabb bounds{group.front() - half, group.front() + half};
                const uint32_t first = static_cast<uint32_t>(data.size());
                for (const Vec3& place : group) {
                    data.push_back(InstanceBatches::MakeData(MeshInstance{mesh, Material{{}, tint}, Mat4::Translation(place) * Mat4::Scale(half * 2.0f)}));
                    if (fading) {
                        InstanceBatches::Fade(data.back(), place, 1.0f);
                    }
                    bounds.Extend(place - half);
                    bounds.Extend(place + half);
                }
                groups.push_back({bounds, first, static_cast<uint32_t>(group.size())});
            }
            buffer = device.CreateBuffer({BufferUsage::Vertex, static_cast<uint32_t>(data.size() * sizeof(InstanceData)), "ScatterCases"_intern}, GpuPass::BytesOfAll(data));
            EXPECT_TRUE(buffer);
        }

        /// The set over them, which this object outlives
        [[nodiscard]] InstanceSet Set(float shadowDistance) const {
            InstanceSet set;
            set.mesh = mesh;
            set.material = Material{{}, tint};
            set.instances = buffer.Get();
            set.groups = {groups.data(), groups.size()};
            set.shadowDistance = shadowDistance;
            return set;
        }

        Mesh* mesh;
        Color tint;
        Vector<InstanceGroup> groups;
        IntrusivePtr<IGpuBuffer> buffer;
    };

    /// The floor of GpuShadow::FloorScene alone, under a light straight down
    struct Field : GpuShadow::FloorScene {
        explicit Field(IRenderer& backend) : GpuShadow::FloorScene(backend) {
            scene.instances.pop_back();
            scene.light.direction = Vec3{0.0f, -1.0f, 0.0f};
        }

        /// The top of the copy at @p place shows @p tint in the light
        void ExpectCopy(const PixelBuffer& image, const Vec3& place, const Color& tint) const {
            SCOPED_TRACE(::testing::Message() << "the copy at " << place.x << " " << place.y << " " << place.z);
            const Vec3 top = place + Vec3{0.0f, kHalf, 0.0f};
            ExpectAt(image, top, GpuShadow::Surface(scene, Vec3{0.0f, 1.0f, 0.0f}, tint, true, top));
        }

        /// The floor under @p place is in the shadow of what stands there, or in the light
        void ExpectUnder(const PixelBuffer& image, const Vec3& place, bool shadowed) const {
            SCOPED_TRACE(::testing::Message() << "the floor under " << place.x << " " << place.y << " " << place.z);
            const Vec3 under = OnFloor(place);
            ExpectAt(image, under, FloorAt(under, !shadowed));
        }
    };

    /// Pixels of the picture, the ends excluded
    struct PixelRect {
        uint32_t left = 0;
        uint32_t top = 0;
        uint32_t right = 0;
        uint32_t bottom = 0;

        [[nodiscard]] bool Holds(uint32_t x, uint32_t y) const {
            return x >= left && x < right && y >= top && y < bottom;
        }
    };

    /// The pixels that can show the copy at @p place or its shadow under a light straight down
    inline PixelRect RectOf(const Scene3D& scene, const Vec3& place) {
        constexpr float kWidth = static_cast<float>(GpuShadow::kSceneWidth);
        constexpr float kTall = static_cast<float>(GpuShadow::kSceneHeight);
        const Mat4 viewProjection = Renderer3D::ViewProjection(scene.camera, kWidth / kTall);
        Vec2 low{kWidth, kTall};
        Vec2 high{0.0f, 0.0f};
        for (const float x : {place.x - kHalf, place.x + kHalf}) {
            for (const float y : {0.0f, place.y + kHalf}) {
                for (const float z : {place.z - kHalf, place.z + kHalf}) {
                    const Vec2 uv = ShadowMapUv(viewProjection.TransformPoint(Vec3{x, y, z}));  // as FloorScene::ExpectAt()
                    low = {std::min(low.x, uv.x * kWidth), std::min(low.y, uv.y * kTall)};
                    high = {std::max(high.x, uv.x * kWidth), std::max(high.y, uv.y * kTall)};
                }
            }
        }
        return {static_cast<uint32_t>(low.x) - kRectMargin, static_cast<uint32_t>(low.y) - kRectMargin, static_cast<uint32_t>(high.x) + 1 + kRectMargin,
                static_cast<uint32_t>(high.y) + 1 + kRectMargin};
    }

    /// Every pixel of @p image is that of @p inside within @p rects and that of @p outside elsewhere, to the byte
    inline void ExpectPieces(const PixelBuffer& image, const Vector<PixelRect>& rects, const PixelBuffer& inside, const PixelBuffer& outside) {
        ASSERT_EQ(image.rgba.size(), static_cast<size_t>(GpuShadow::kSceneWidth) * GpuShadow::kSceneHeight * kPixelChannels);
        ASSERT_EQ(inside.rgba.size(), image.rgba.size());
        ASSERT_EQ(outside.rgba.size(), image.rgba.size());
        size_t wrong = 0;
        for (uint32_t y = 0; y < GpuShadow::kSceneHeight; ++y) {
            for (uint32_t x = 0; x < GpuShadow::kSceneWidth; ++x) {
                const bool held = std::any_of(rects.begin(), rects.end(), [x, y](const PixelRect& rect) { return rect.Holds(x, y); });
                const PixelBuffer& wanted = held ? inside : outside;
                const size_t offset = (static_cast<size_t>(y) * GpuShadow::kSceneWidth + x) * kPixelChannels;
                if (!std::equal(image.rgba.begin() + offset, image.rgba.begin() + offset + kPixelChannels, wanted.rgba.begin() + offset) && wrong++ == 0) {
                    ADD_FAILURE() << "the first wrong pixel is (" << x << ", " << y << "), " << (held ? "inside" : "outside") << " the rects";
                }
            }
        }
        EXPECT_EQ(wrong, 0u) << "wrong pixels";
    }

    /// Groups of two sets draw their copies from their own parts of the buffers, and a group out of view is left out of both passes, while the
    /// one behind it in the buffer stands where it did
    inline void ExpectGroupsToBeDrawnFromTheirPartOfTheBufferAndThoseOutOfViewLeftOut(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Field field(backend);
        const Vec3 first{-2.1f, kHeight, 0.0f};
        const Vec3 second{-0.7f, kHeight, 0.0f};
        const Vec3 third{0.7f, kHeight, 0.0f};
        const Vec3 fourth{2.1f, kHeight, 0.0f};
        const Copies copies(*device, *field.cube, kFirstTint, {{first, second}, {Vec3{30.0f, kHeight, 0.0f}, Vec3{31.4f, kHeight, 0.0f}}, {third}});
        const Copies others(*device, *field.cube, kSecondTint, {{fourth}});
        field.scene.instanceSets = {copies.Set(kEveryDistance), others.Set(kEveryDistance)};

        backend.TakeRenderCounters();
        const PixelBuffer image = field.Capture(backend);
        const RenderCounters counters = backend.TakeRenderCounters();
        EXPECT_EQ(counters.drawCalls, 8u) << "the floor and each of the three groups in view, into the map and into the picture";
        EXPECT_EQ(counters.groupedInstances, 4u);
        EXPECT_EQ(counters.culledInstances, 2u);
        EXPECT_EQ(counters.culledShadowInstances, 2u);

        for (const Vec3& place : {first, second, third}) {
            field.ExpectCopy(image, place, kFirstTint);
            field.ExpectUnder(image, place, true);
        }
        field.ExpectCopy(image, fourth, kSecondTint);
        field.ExpectUnder(image, fourth, true);
        // Between two shadows
        field.ExpectUnder(image, Vec3{0.0f, kHeight, 0.0f}, false);
    }

    /// A group casts within the shadow distance of its set and not past it
    inline void ExpectAGroupToShadowTheFloorWithinTheShadowDistanceAlone(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Field field(backend);
        // One nearer to the camera than the first shadow distance below, one farther
        const Vec3 near{-1.2f, kHeight, 1.0f};
        const Vec3 far{1.5f, kHeight, -1.5f};
        const Copies copies(*device, *field.cube, kFirstTint, {{near}, {far}});

        struct Setting {
            float distance;
            bool nearCasts;
            bool farCasts;
        };
        for (const Setting& setting : {Setting{7.3f, true, false}, Setting{kEveryDistance, true, true}, Setting{0.0f, false, false}}) {
            SCOPED_TRACE(::testing::Message() << "shadow distance " << setting.distance);
            field.scene.instanceSets = {copies.Set(setting.distance)};
            backend.TakeRenderCounters();
            const PixelBuffer image = field.Capture(backend);
            const RenderCounters counters = backend.TakeRenderCounters();
            EXPECT_EQ(counters.groupedInstances, 2u);
            EXPECT_EQ(counters.culledShadowInstances, (setting.nearCasts ? 0u : 1u) + (setting.farCasts ? 0u : 1u));
            field.ExpectCopy(image, near, kFirstTint);
            field.ExpectCopy(image, far, kFirstTint);
            field.ExpectUnder(image, near, setting.nearCasts);
            field.ExpectUnder(image, far, setting.farCasts);
        }
    }

    /// A lower density takes copies and their shadows out of the picture and changes nothing else of it; 0 leaves the picture of no set
    inline void ExpectALowerDensityToLeaveWhatStaysAsItWasAndZeroToDrawNone(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Field field(backend);
        const Vec3 first{-2.1f, kHeight, 0.0f};
        const Vec3 second{-0.7f, kHeight, 0.0f};
        const Vec3 third{0.7f, kHeight, 0.0f};
        const Vec3 fourth{2.1f, kHeight, 0.0f};
        const Copies copies(*device, *field.cube, kFirstTint, {{first, second}, {third, fourth}});
        const PixelBuffer plain = field.Capture(backend);
        field.scene.instanceSets = {copies.Set(kEveryDistance)};

        const PixelBuffer full = field.Capture(backend);
        for (const Vec3& place : {first, second, third, fourth}) {
            field.ExpectCopy(full, place, kFirstTint);
            field.ExpectUnder(full, place, true);
        }

        // The first of the two of each group stays
        field.scene.instanceSets[0].density = 0.5f;
        backend.TakeRenderCounters();
        const PixelBuffer half = field.Capture(backend);
        EXPECT_EQ(backend.TakeRenderCounters().groupedInstances, 2u);
        for (const Vec3& place : {first, third}) {
            field.ExpectCopy(half, place, kFirstTint);
            field.ExpectUnder(half, place, true);
        }
        ExpectPieces(half, {RectOf(field.scene, second), RectOf(field.scene, fourth)}, plain, full);

        field.scene.instanceSets[0].density = 0.0f;
        backend.TakeRenderCounters();
        const PixelBuffer none = field.Capture(backend);
        const RenderCounters counters = backend.TakeRenderCounters();
        EXPECT_EQ(counters.drawCalls, 2u) << "the floor alone, into the map and into the picture";
        EXPECT_EQ(counters.groupedInstances, 0u);
        ExpectPieces(none, {}, plain, plain);
    }

    /// With cascades the groups cast as with one map, and one far above the view, toward the light, is a caster the cascades reach
    inline void ExpectGroupsToShadowTheFloorWithCascades(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Field field(backend);
        const Vec3 near{-1.2f, kHeight, 1.0f};
        const Vec3 far{1.5f, kHeight, -1.5f};
        const Vec3 high{1.6f, 60.0f, 1.4f};
        const Copies copies(*device, *field.cube, kFirstTint, {{near}, {far}});
        const Copies above(*device, *field.cube, kSecondTint, {{high}});
        field.scene.instanceSets = {copies.Set(7.3f), above.Set(kEveryDistance)};
        field.scene.light.shadow->distance = 16.0f;

        for (const uint32_t cascades : {1u, 2u, kMaxShadowCascades}) {
            SCOPED_TRACE(::testing::Message() << cascades << " cascades");
            field.scene.light.shadow->cascades = cascades;
            backend.TakeRenderCounters();
            const PixelBuffer image = field.Capture(backend);
            const RenderCounters counters = backend.TakeRenderCounters();
            EXPECT_EQ(counters.groupedInstances, 2u);
            EXPECT_EQ(counters.culledInstances, 1u) << "the one above the view";
            EXPECT_EQ(counters.culledShadowInstances, 1u) << "the one past the shadow distance";
            field.ExpectCopy(image, near, kFirstTint);
            field.ExpectCopy(image, far, kFirstTint);
            field.ExpectUnder(image, near, true);
            field.ExpectUnder(image, far, false);
            field.ExpectUnder(image, high, true);
        }
    }

}  // namespace BECore::Tests::GpuScatter
