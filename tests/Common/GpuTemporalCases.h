#pragma once

// The temporal anti-aliasing of Renderer3D on pixels, over moments named by TemporalFrame::frame. The tests of the GPU backends call these
// cases; every case takes a started backend with a back buffer of kWidth x kHeight. The pictures are lit by a white ambient light alone, so a
// quad facing the camera is one flat colour, and they are compared by the green of their pixels (all colours are greys).

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuHdrCases.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuTemporal {

    using GpuHdr::DrawsIntoFloatTargets;

    inline constexpr uint32_t kWidth = 160;
    inline constexpr uint32_t kHeight = 120;
    inline constexpr float kBackDepth = 8.0f;
    inline constexpr float kFrontDepth = 4.0f;
    inline constexpr uint8_t kBackGrey = 40;
    inline constexpr uint8_t kFrontGrey = 230;
    /// Moments after which a picture of a still scene has settled
    inline constexpr uint32_t kSettleMoments = 2 * kJitterLength;

    inline int Grey(const PixelBuffer& image, uint32_t x, uint32_t y) {
        const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels + 1;
        if (x >= image.width || y >= image.height || offset >= image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << x << ", " << y << ") in an image of " << image.width << " x " << image.height;
            return 0;
        }
        return image.rgba[offset];
    }

    /// The largest difference of a channel between the pixels [left, right) x [top, bottom) of the two
    inline int Difference(const PixelBuffer& first, const PixelBuffer& second, uint32_t left = 0, uint32_t top = 0, uint32_t right = kWidth, uint32_t bottom = kHeight) {
        if (first.rgba.size() != second.rgba.size() || first.width != second.width) {
            ADD_FAILURE() << "pictures of different sizes";
            return 255;
        }
        int largest = 0;
        for (uint32_t y = top; y < bottom; ++y) {
            for (uint32_t x = left; x < right; ++x) {
                const size_t offset = (static_cast<size_t>(y) * first.width + x) * kPixelChannels;
                for (size_t channel = 0; channel + 1 < kPixelChannels; ++channel) {
                    largest = std::max(largest, std::abs(int{first.rgba[offset + channel]} - int{second.rgba[offset + channel]}));
                }
            }
        }
        return largest;
    }

    /// A camera at the origin looking down -Z and a Renderer3D the case keeps across its pictures
    struct Scene {
        explicit Scene(IRenderer& backend) : device(backend.GetGpuDevice()) {
            if (device) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            // Half the picture's height at a distance is half that distance, so a pixel there is distance / kHeight wide
            scene.camera.fovYRadians = 2.0f * std::atan(0.5f);
            scene.camera.position = Vec3{0.0f, 0.0f, 0.0f};
            scene.camera.target = Vec3{0.0f, 0.0f, -1.0f};
            scene.camera.nearPlane = 0.5f;
            scene.camera.farPlane = 100.0f;
            scene.light.intensity = 0.0f;
            scene.ambient.intensity = 1.0f;
            scene.post.tonemap = Tonemap::Aces;
            scene.post.taa.enabled = true;
        }

        /// The place in the world of the point (@p x, @p y) in pixels of the first camera's picture at the view depth @p depth
        [[nodiscard]] static Vec3 PlaceOf(float x, float y, float depth) {
            const float pixel = depth / static_cast<float>(kHeight);
            return {(x - static_cast<float>(kWidth) * 0.5f) * pixel, (static_cast<float>(kHeight) * 0.5f - y) * pixel, -depth};
        }

        /// A quad whose picture by the first camera is @p width x @p height pixels about (@p x, @p y), turned by @p turn radians
        MeshInstance& Add(float x, float y, float width, float height, float depth, uint8_t grey, float turn = 0.0f) {
            const float half = 0.5f * depth / static_cast<float>(kHeight);
            const Mat4 model = Mat4::Translation(PlaceOf(x, y, depth)) * Mat4::RotationZ(turn) * Mat4::Scale(Vec3{width * half, height * half, 1.0f});
            scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, Color{grey, grey, grey, 255}}, model});
            return scene.instances.back();
        }

        /// A background that covers the picture, and what a camera that pans a little sees besides it
        void AddBackground(uint8_t grey = kBackGrey) {
            Add(kWidth * 0.5f, kHeight * 0.5f, kWidth * 1.5f, kHeight * 1.5f, kBackDepth, grey);
        }

        /// The picture of the moment @p key
        PixelBuffer Capture(IRenderer& backend, uint64_t key) {
            scene.temporal.frame = key;
            const LogRecorder log;
            PixelBuffer image = CaptureFrame(backend, Color{0, 0, 0, 255}, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {}), 0u);
            return image;
        }

        /// The pictures of the moments after @p key up to @p key + @p count, the last one returned
        PixelBuffer Run(IRenderer& backend, uint64_t key, uint32_t count) {
            PixelBuffer image;
            for (uint32_t i = 1; i <= count; ++i) {
                image = Capture(backend, key + i);
            }
            return image;
        }

        IGpuDevice* device = nullptr;
        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    /// How many pixels of the picture are neither @p low nor @p high, by more than a few levels
    inline uint32_t CountBetween(const PixelBuffer& image, int low, int high) {
        uint32_t count = 0;
        for (uint32_t y = 0; y < image.height; ++y) {
            for (uint32_t x = 0; x < image.width; ++x) {
                const int grey = Grey(image, x, y);
                count += grey > low + 8 && grey < high - 8 ? 1 : 0;
            }
        }
        return count;
    }

    /// A slanted edge gets levels between its two sides, which the aliased picture has none of; at half the render scale too
    inline void ExpectASlantedEdgeToGetIntermediateLevels(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const float renderScale : {1.0f, 0.5f}) {
            SCOPED_TRACE(::testing::Message() << "render scale " << renderScale);
            Scene scene(backend);
            scene.scene.renderScale = renderScale;
            scene.AddBackground();
            scene.Add(40.0f, 60.0f, 80.0f, 200.0f, kFrontDepth, kFrontGrey, 0.15f);
            scene.scene.post.taa.enabled = false;
            const PixelBuffer aliased = scene.Capture(backend, 1);
            const int low = Grey(aliased, 140, 60);
            const int high = Grey(aliased, 10, 60);
            ASSERT_GT(high - low, 80);

            scene.scene.post.taa.enabled = true;
            const PixelBuffer blended = scene.Run(backend, 1, kSettleMoments);

            // The stretch of a smaller picture makes some levels of its own
            EXPECT_GT(CountBetween(blended, low, high), CountBetween(aliased, low, high) + kHeight / 2);
            EXPECT_NEAR(Grey(blended, 140, 60), low, 3);
            EXPECT_NEAR(Grey(blended, 10, 60), high, 3);
        }
    }

    /// The linear light of a level of an sRGB picture, so that the shares of a pixel add up
    inline float Light(const PixelBuffer& image, uint32_t x, uint32_t y) {
        const float value = static_cast<float>(Grey(image, x, y)) / 255.0f;
        return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
    }

    /// What a bar thinner than a pixel adds to a row, moment by moment
    struct BarTrace {
        float least = 1.0e9f;
        float most = 0.0f;
    };

    /// The share of a whole pixel's contrast that the bar adds to the middle row, over @p moments moments of a camera that moves by
    /// @p pan pixels of the bar's picture at each, after it has settled
    inline BarTrace TraceAThinBar(IRenderer& backend, bool antiAliased, float pan, uint32_t moments) {
        constexpr float kBarX = 80.3f;
        constexpr float kBarWidth = 0.6f;
        constexpr uint32_t kReach = 8;
        Scene scene(backend);
        scene.scene.post.taa.enabled = antiAliased;
        scene.AddBackground();
        scene.Add(kBarX, 60.0f, kBarWidth, 100.0f, kFrontDepth, 255);
        // The contrast of a whole pixel, from a bar wide enough to have one
        Scene wide(backend);
        wide.scene.post.taa.enabled = false;
        wide.AddBackground();
        wide.Add(80.0f, 60.0f, 8.0f, 100.0f, kFrontDepth, 255);
        const PixelBuffer whole = wide.Capture(backend, 1);
        const float contrast = Light(whole, 80, 60) - Light(whole, 20, 60);

        BarTrace trace;
        for (uint32_t moment = 1; moment <= kSettleMoments + moments; ++moment) {
            scene.scene.camera.position.x = pan * static_cast<float>(moment) * kFrontDepth / static_cast<float>(kHeight);
            scene.scene.camera.target = scene.scene.camera.position + Vec3{0.0f, 0.0f, -1.0f};
            const PixelBuffer image = scene.Capture(backend, moment);
            if (moment <= kSettleMoments) {
                continue;
            }
            const uint32_t middle = static_cast<uint32_t>(kBarX - pan * static_cast<float>(moment));
            float sum = 0.0f;
            for (uint32_t x = middle - kReach; x <= middle + kReach; ++x) {
                sum += Light(image, x, 60) - Light(image, 20, 60);
            }
            trace.least = std::min(trace.least, sum / contrast);
            trace.most = std::max(trace.most, sum / contrast);
        }
        return trace;
    }

    /// A bar thinner than a pixel, still or under a slow pan, changes far less from moment to moment than in the aliased picture, and never
    /// vanishes
    inline void ExpectAThinBarToHoldUnderASlowPan(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const float pan : {0.0f, 0.2f}) {
            SCOPED_TRACE(::testing::Message() << "a pan of " << pan << " pixels a moment");
            const BarTrace blended = TraceAThinBar(backend, true, pan, 2 * kJitterLength);
            EXPECT_GT(blended.least, 0.15f) << "most " << blended.most;
            EXPECT_LT(blended.most, 1.0f) << "least " << blended.least;
            if (pan > 0.0f) {
                const BarTrace aliased = TraceAThinBar(backend, false, pan, 2 * kJitterLength);
                ASSERT_GT(aliased.most - aliased.least, 0.5f) << "the aliased bar comes and goes";
                EXPECT_LT(blended.most - blended.least, 0.5f * (aliased.most - aliased.least));
            }
        }
    }

    /// A thin bar that moves fast, by itself or after standing still, leaves no trail where it was
    inline void ExpectAFastBarToLeaveNoTrail(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kStep = 9.0f;
        constexpr uint32_t kMoments = 8;
        Scene scene(backend);
        scene.AddBackground();
        scene.Add(20.0f, 60.0f, 1.5f, 100.0f, kFrontDepth, 255).motionId = 1;
        const Mat4 start = scene.scene.instances[1].model;
        const PixelBuffer still = scene.Run(backend, 0, kSettleMoments);
        const int background = Grey(still, 140, 60);
        ASSERT_GT(Grey(still, 19, 60) + Grey(still, 20, 60) - 2 * background, 60) << "the bar is seen where it stands";

        const auto pixelsOn = [](uint32_t moment) { return 20 + static_cast<uint32_t>(kStep) * moment; };
        const auto expectBackground = [&](const PixelBuffer& image, uint32_t from, uint32_t to, uint32_t moment) {
            for (uint32_t x = from; x < to; ++x) {
                EXPECT_NEAR(Grey(image, x, 60), background, 4) << "at " << x << " of moment " << moment;
            }
        };
        for (uint32_t i = 1; i <= kMoments; ++i) {
            scene.scene.instances[1].model = Mat4::Translation(Vec3{kStep * static_cast<float>(i) * kFrontDepth / static_cast<float>(kHeight), 0.0f, 0.0f}) * start;
            const PixelBuffer moved = scene.Capture(backend, kSettleMoments + i);
            const uint32_t now = pixelsOn(i);
            EXPECT_GT(Grey(moved, now - 1, 60) + Grey(moved, now, 60) - 2 * background, 60) << "the bar is seen where it is, at moment " << i;
            // Where it was as it moved: clear at once
            if (i > 1) {
                expectBackground(moved, 26, now - 6, i);
            }
            // Where it stood still: its memory lasts a jitter cycle at most
            if (i == kMoments) {
                expectBackground(moved, 12, 26, i);
            }
        }
    }

    /// What a moved block uncovers is the picture of a renderer that never had the block
    inline void ExpectUncoveredBackgroundToBeFresh(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        Scene plain(backend);
        for (Scene* each : {&scene, &plain}) {
            each->AddBackground();
            // Detail behind the block, so that there is something to be wrong about
            each->Add(50.0f, 40.0f, 14.0f, 14.0f, 6.0f, 140);
            each->Add(62.0f, 70.0f, 10.0f, 20.0f, 6.0f, 90);
        }
        scene.Add(55.0f, 60.0f, 40.0f, 80.0f, kFrontDepth, kFrontGrey).motionId = 1;
        plain.Add(135.0f, 60.0f, 40.0f, 80.0f, kFrontDepth, kFrontGrey);
        scene.Run(backend, 0, kSettleMoments);
        plain.Run(backend, 0, kSettleMoments);

        // The block jumps to where the other renderer has had it all along: where it was, the two see the same from then on
        scene.scene.instances.back().model = plain.scene.instances.back().model;
        for (uint32_t i = 1; i <= kJitterLength; ++i) {
            const PixelBuffer uncovered = scene.Capture(backend, kSettleMoments + i);
            const PixelBuffer settled = plain.Capture(backend, kSettleMoments + i);
            // A few pixels in from the border of where the block was
            EXPECT_LE(Difference(uncovered, settled, 39, 24, 71, 96), 4) << "at moment " << i;
        }
    }

    /// A surface that changes its colour is followed at once
    inline void ExpectAColorChangeToBeFollowed(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddBackground();
        scene.Add(80.0f, 60.0f, 60.0f, 60.0f, kFrontDepth, kFrontGrey);
        const PixelBuffer before = scene.Run(backend, 0, kSettleMoments);
        scene.scene.instances[1].material.tint = Color{100, 100, 100, 255};
        const PixelBuffer after = scene.Capture(backend, kSettleMoments + 1);
        scene.scene.post.taa.enabled = false;
        const PixelBuffer wanted = scene.Capture(backend, kSettleMoments + 1);
        ASSERT_GT(Grey(before, 80, 60) - Grey(wanted, 80, 60), 60);
        EXPECT_NEAR(Grey(after, 80, 60), Grey(wanted, 80, 60), 3);
        EXPECT_NEAR(Grey(after, 60, 45), Grey(wanted, 60, 45), 3);
    }

    /// The scene of the cases about which history a picture has: a slanted edge and a thin bar, seen by a camera that pans
    inline void AddEdges(Scene& scene) {
        scene.AddBackground();
        scene.Add(50.0f, 60.0f, 50.0f, 90.0f, kFrontDepth, kFrontGrey, 0.2f);
        scene.Add(110.3f, 60.0f, 0.7f, 100.0f, kFrontDepth, 255);
    }

    inline void Pan(Scene& scene, uint64_t key) {
        scene.scene.camera.position.x = 0.003f * static_cast<float>(key);
        scene.scene.camera.target = scene.scene.camera.position + Vec3{0.0f, 0.0f, -1.0f};
    }

    inline PixelBuffer CapturePanned(IRenderer& backend, Scene& scene, uint64_t key) {
        Pan(scene, key);
        return scene.Capture(backend, key);
    }

    /// The same moments give the same bytes: however often one is drawn and by whichever renderer. A cut and another size give the picture of a
    /// renderer that had drawn nothing, and off again that of one that never anti-aliased
    inline void ExpectMomentsToBeRepeatable(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene first(backend);
        Scene second(backend);
        AddEdges(first);
        AddEdges(second);
        PixelBuffer one;
        for (uint64_t key = 1; key <= 5; ++key) {
            one = CapturePanned(backend, first, key);
            EXPECT_EQ(Difference(one, CapturePanned(backend, second, key)), 0) << "two renderers at " << key;
        }
        EXPECT_EQ(Difference(one, first.Capture(backend, 5)), 0) << "drawn again";
        EXPECT_EQ(Difference(one, first.Capture(backend, 5)), 0) << "and again";
        EXPECT_EQ(Difference(CapturePanned(backend, first, 6), CapturePanned(backend, second, 6)), 0) << "the moment after it was drawn again";

        first.scene.temporal.cut = 1;
        Scene cut(backend);
        AddEdges(cut);
        cut.scene.temporal.cut = 1;
        const PixelBuffer afterCut = CapturePanned(backend, first, 7);
        EXPECT_EQ(Difference(afterCut, CapturePanned(backend, cut, 7)), 0) << "a cut";
        EXPECT_GT(Difference(afterCut, CapturePanned(backend, second, 7)), 8) << "the history of the other one is seen";

        first.scene.renderScale = 0.5f;
        Scene small(backend);
        AddEdges(small);
        small.scene.temporal.cut = 1;
        small.scene.renderScale = 0.5f;
        EXPECT_EQ(Difference(CapturePanned(backend, first, 8), CapturePanned(backend, small, 8)), 0) << "another size";

        first.scene.renderScale = 1.0f;
        first.scene.post.taa.enabled = false;
        Scene never(backend);
        AddEdges(never);
        never.scene.post.taa.enabled = false;
        EXPECT_EQ(Difference(CapturePanned(backend, first, 9), CapturePanned(backend, never, 9)), 0) << "off again";
    }

}  // namespace BECore::Tests::GpuTemporal
