#pragma once

// Renderer3D drawing the 3D picture below the output's size and stretching it over the output (Scene3D::renderScale) on pixels. The tests of the
// GPU backends call these cases, so they expect the same pixels of each; every case takes a started backend with a back buffer of
// GpuHdr::kWidth x kHeight. A lit rectangle facing the camera, "the box" below, sits off both axes of symmetry, so a flipped or shifted picture
// shows, and its edges are on even pixel borders, so half the size covers the same area: only the stretch tells the two pictures apart, along them.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuLdrCases.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuScale {

    using GpuHdr::DrawsIntoFloatTargets;
    using GpuHdr::kHeight;
    using GpuHdr::kWidth;
    using GpuLdr::ColorAt;
    using GpuLdr::Differences;
    using GpuLdr::Distance;
    using GpuLdr::Spot;

    inline constexpr float kScale = 0.5f;
    // The box in pixels of the output, from its left and top border to past its right and bottom one
    inline constexpr uint32_t kLeft = 8;
    inline constexpr uint32_t kTop = 6;
    inline constexpr uint32_t kRight = 30;
    inline constexpr uint32_t kBottom = 26;
    /// How far from an edge of the box the stretch, and FXAA at the small size, reach
    inline constexpr uint32_t kMargin = 4;
    // A 2D rect away from the box, on odd borders, which no pixel of the small size has
    inline constexpr uint32_t kRectLeft = 39;
    inline constexpr uint32_t kRectTop = 29;
    inline constexpr uint32_t kRectRight = 48;
    inline constexpr uint32_t kRectBottom = 36;
    inline const Color kRectColor{220, 120, 30, 255};
    // Of the bound render target: another size and shape than the back buffer's
    inline constexpr uint32_t kTargetWidth = 80;
    inline constexpr uint32_t kTargetHeight = 56;

    /// The box in front of a camera, for an output of the given size
    struct Scene {
        Scene(IRenderer& backend, uint32_t width, uint32_t height) {
            scene.camera.position = Vec3{0.0f, 0.0f, GpuLdr::kCameraDistance};
            scene.camera.fovYRadians = GpuLdr::kCameraFovY;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.light.intensity = GpuLdr::kSunIntensity;
            scene.ambient.intensity = 0.0f;
            // The plane of the box is kCameraDistance away: the world size of a pixel there
            const float pixel = 2.0f * GpuLdr::kCameraDistance * std::tan(GpuLdr::kCameraFovY * 0.5f) / static_cast<float>(height);
            const auto worldX = [&](uint32_t x) { return (static_cast<float>(x) - static_cast<float>(width) * 0.5f) * pixel; };
            const auto worldY = [&](uint32_t y) { return (static_cast<float>(height) * 0.5f - static_cast<float>(y)) * pixel; };
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(worldX(kLeft), worldY(kBottom), worldX(kRight), worldY(kTop), 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, GpuLdr::kTint}, Mat4::Identity()});
        }

        struct Frame {
            PixelBuffer image;
            size_t problems = 0;  ///< the errors and warnings the frame logged
        };

        /// One frame at @p renderScale, with the 2D rect after the pass when @p rect asks
        Frame Capture(IRenderer& backend, float renderScale, bool rect = false) {
            const LogRecorder log;
            Frame frame;
            frame.image = CaptureFrame(backend, GpuHdr::kBackground, [&] { Draw(backend, renderScale, rect); });
            frame.problems = Problems(log);
            return frame;
        }

        /// The same into @p target, bound the way the editor's viewport binds its own
        Frame CaptureInto(IRenderer& backend, const IntrusivePtr<IRenderTarget>& target, float renderScale) {
            const LogRecorder log;
            Frame frame;
            Optional<CaptureResult> taken;
            backend.BeginFrame(Color{0, 0, 0, 255});
            backend.Clear(GpuHdr::kBackground);
            backend.SetRenderTarget(target.Get());
            Draw(backend, renderScale, false);
            backend.UnsetRenderTarget();
            backend.RequestTargetCapture(target, [&taken](CaptureResult result) { taken = std::move(result); });
            backend.Present();
            backend.WaitIdle();
            if (taken && taken->has_value()) {
                frame.image = std::move(taken->value());
            } else {
                ADD_FAILURE() << "the target was not read back";
                backend.RequestTargetCapture(target, [](CaptureResult) {});  // the callback must not outlive `taken`
            }
            frame.problems = Problems(log);
            return frame;
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;

    private:
        void Draw(IRenderer& backend, float renderScale, bool rect) {
            scene.renderScale = renderScale;
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
            EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            if (rect) {
                backend.DrawFilledRect(static_cast<float>(kRectLeft), static_cast<float>(kRectTop), static_cast<float>(kRectRight - kRectLeft), static_cast<float>(kRectBottom - kRectTop), kRectColor);
            }
        }

        static size_t Problems(const LogRecorder& log) {
            LogEvent::Flush();
            return log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {});
        }
    };

    /// @p scaled is @p whole well inside the box and well outside it, and is not on the pixels on either side of its four edges
    inline void ExpectTheStretchToShowAlongTheEdgesOnly(const PixelBuffer& scaled, const PixelBuffer& whole, const char* what) {
        ASSERT_EQ(scaled.rgba.size(), whole.rgba.size()) << what;
        const auto differs = [&](uint32_t x, uint32_t y) { return Distance(ColorAt(scaled, {x, y}), ColorAt(whole, {x, y})) > kPixelTolerance; };
        const auto inBox = [](uint32_t x, uint32_t y, uint32_t left, uint32_t top, uint32_t right, uint32_t bottom) { return x >= left && x < right && y >= top && y < bottom; };
        Differences away;
        for (uint32_t y = 0; y < whole.height; ++y) {
            for (uint32_t x = 0; x < whole.width; ++x) {
                const bool nearAnEdge =
                    inBox(x, y, kLeft - kMargin, kTop - kMargin, kRight + kMargin, kBottom + kMargin) && !inBox(x, y, kLeft + kMargin, kTop + kMargin, kRight - kMargin, kBottom - kMargin);
                if (!nearAnEdge && differs(x, y)) {
                    away.Add({x, y}, "differs from the whole size");
                }
            }
        }
        away.ExpectNone(what);
        ASSERT_GT(Distance(ColorAt(whole, {kLeft + kMargin, kTop + kMargin}), ColorAt(whole, {0, 0})), 40) << what << ": the box is told from its background";

        Differences sharp;
        const auto expectSoft = [&](uint32_t x, uint32_t y) {
            if (!differs(x, y)) {
                sharp.Add({x, y}, "as sharp as at the whole size");
            }
        };
        for (uint32_t y = kTop + kMargin; y < kBottom - kMargin; ++y) {
            for (const uint32_t x : {kLeft - 1, kLeft, kRight - 1, kRight}) {
                expectSoft(x, y);
            }
        }
        for (uint32_t x = kLeft + kMargin; x < kRight - kMargin; ++x) {
            for (const uint32_t y : {kTop - 1, kTop, kBottom - 1, kBottom}) {
                expectSoft(x, y);
            }
        }
        sharp.ExpectNone(what);
    }

    /// The straight pass: the small picture stands where the whole one does, over the same background
    inline void ExpectAScaledPictureWhereTheWholeOneIs(IRenderer& backend) {
        Scene scene(backend, kWidth, kHeight);
        const Scene::Frame whole = scene.Capture(backend, 1.0f);
        const Scene::Frame scaled = scene.Capture(backend, kScale);
        const Scene::Frame again = scene.Capture(backend, 1.0f);
        EXPECT_EQ(whole.problems + scaled.problems + again.problems, 0u);

        ExpectTheStretchToShowAlongTheEdgesOnly(scaled.image, whole.image, "no tonemap");
        GpuLdr::ExpectSamePicture(again.image, whole.image, kPixelTolerance, "the whole size after the small one");
    }

    /// The post chain at the small size, FXAA included, then the stretch
    inline void ExpectAScaledPostChainWhereTheWholeOneIs(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend, kWidth, kHeight);
        for (const bool fxaa : {false, true}) {
            scene.scene.post.tonemap = Tonemap::Aces;
            scene.scene.post.ldr.fxaa = fxaa;
            const Scene::Frame whole = scene.Capture(backend, 1.0f);
            const Scene::Frame scaled = scene.Capture(backend, kScale);
            EXPECT_EQ(whole.problems + scaled.problems, 0u);
            ExpectTheStretchToShowAlongTheEdgesOnly(scaled.image, whole.image, fxaa ? "Aces and FXAA" : "Aces");
        }
    }

    /// What is drawn after Render() is drawn at the output's size: every border pixel of the rect is its colour and the ones next to it are not
    inline void ExpectTheTwoDToStaySharpOverAScaledPicture(IRenderer& backend) {
        Scene scene(backend, kWidth, kHeight);
        const Scene::Frame frame = scene.Capture(backend, kScale, true);
        EXPECT_EQ(frame.problems, 0u);

        for (uint32_t x = kRectLeft; x < kRectRight; ++x) {
            ExpectPixel(frame.image, x, kRectTop, kRectColor);
            ExpectPixel(frame.image, x, kRectBottom - 1, kRectColor);
            ExpectPixel(frame.image, x, kRectTop - 1, GpuHdr::kBackground);
            ExpectPixel(frame.image, x, kRectBottom, GpuHdr::kBackground);
        }
        for (uint32_t y = kRectTop; y < kRectBottom; ++y) {
            ExpectPixel(frame.image, kRectLeft, y, kRectColor);
            ExpectPixel(frame.image, kRectRight - 1, y, kRectColor);
            ExpectPixel(frame.image, kRectLeft - 1, y, GpuHdr::kBackground);
            ExpectPixel(frame.image, kRectRight, y, GpuHdr::kBackground);
        }
    }

    /// With a render target bound the picture is stretched over that target, over what Clear() named
    inline void ExpectAScaledPictureInABoundTarget(IRenderer& backend) {
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
        ASSERT_TRUE(target);
        Scene scene(backend, kTargetWidth, kTargetHeight);
        const Scene::Frame whole = scene.CaptureInto(backend, target, 1.0f);
        const Scene::Frame scaled = scene.CaptureInto(backend, target, kScale);
        EXPECT_EQ(whole.problems + scaled.problems, 0u);

        ASSERT_EQ(scaled.image.width, kTargetWidth);
        ASSERT_EQ(scaled.image.height, kTargetHeight);
        ExpectPixel(scaled.image, kTargetWidth - 2, kTargetHeight - 2, GpuHdr::kBackground);
        ExpectTheStretchToShowAlongTheEdgesOnly(scaled.image, whole.image, "into a bound target");
    }

}  // namespace BECore::Tests::GpuScale
