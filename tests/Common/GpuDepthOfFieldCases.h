#pragma once

// The depth of field of Renderer3D's post chain on pixels. The tests of the GPU backends call these cases, so they expect the same pixels of
// each; every case takes a started backend with a back buffer of kWidth x kHeight. Quads face the camera at chosen view depths and are placed in
// pixels; no picture is symmetric under either mirror, so a flipped row or column shows. Most cases compare a picture with the same one without
// the effect, so they hold whatever the tonemap makes of a colour.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuLdrCases.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuDepthOfField {

    using GpuHdr::DrawsIntoFloatTargets;
    using GpuLdr::ColorAt;
    using GpuLdr::Differences;
    using GpuLdr::Distance;
    using GpuLdr::ExpectSamePicture;
    using GpuLdr::Spot;

    // High enough that the largest blur is several half texels wide
    inline constexpr uint32_t kWidth = 320;
    inline constexpr uint32_t kHeight = 240;

    inline constexpr float kNearDepth = 2.0f;
    inline constexpr float kFocus = 4.0f;
    inline constexpr float kFarDepth = 16.0f;
    // Focused at kFocus it blurs what is at kFarDepth by 10 pixels and what is at kNearDepth by the largest blur, 12
    inline constexpr float kAperture = 0.45f;

    inline const Color kBlack{0, 0, 0, 255};
    inline constexpr uint8_t kBright = 230;
    inline constexpr uint8_t kDim = 40;
    inline constexpr uint32_t kStripe = 8;  ///< the width of one stripe of a patterned surface

    /// The pixels [left, right) x [top, bottom) of the picture
    struct PixelRect {
        uint32_t left = 0;
        uint32_t top = 0;
        uint32_t right = 0;
        uint32_t bottom = 0;
    };

    inline constexpr PixelRect kWholePicture{0, 0, kWidth, kHeight};

    inline DepthOfFieldSettings Lens(float aperture = kAperture, float focusDistance = kFocus, float maxBlur = 0.05f) {
        return DepthOfFieldSettings{aperture, focusDistance, maxBlur};
    }

    inline DepthOfFieldSettings Off() {
        return Lens(0.0f);
    }

    /// Quads that face a camera at the origin looking down -Z, drawn by a Renderer3D the case keeps across its pictures
    struct Scene {
        explicit Scene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            // Half the picture's height at a distance is half that distance, so a pixel there is distance / kHeight wide
            scene.camera.fovYRadians = 2.0f * std::atan(0.5f);
            scene.camera.position = Vec3{0.0f, 0.0f, 0.0f};
            scene.camera.target = Vec3{0.0f, 0.0f, -1.0f};
            scene.camera.nearPlane = 0.5f;
            scene.camera.farPlane = 100.0f;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.ambient.intensity = 0.0f;
            scene.post.tonemap = Tonemap::Aces;
        }

        /// A grey quad that covers @p rect at the view depth @p depth, turned about its centre by @p turn
        void Add(const PixelRect& rect, float depth, uint8_t grey, float turn = 0.0f) {
            const float pixel = depth / static_cast<float>(kHeight);
            const Vec3 center{(static_cast<float>(rect.left + rect.right) - static_cast<float>(kWidth)) * 0.5f * pixel,
                              (static_cast<float>(kHeight) - static_cast<float>(rect.top + rect.bottom)) * 0.5f * pixel, -depth};
            const Vec3 half{static_cast<float>(rect.right - rect.left) * 0.5f * pixel, static_cast<float>(rect.bottom - rect.top) * 0.5f * pixel, 1.0f};
            scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, Color{grey, grey, grey, 255}}, Mat4::Translation(center) * Mat4::RotationZ(turn) * Mat4::Scale(half)});
        }

        /// Upright bright and dim stripes of @p width pixels that fill @p rect
        void AddStripes(const PixelRect& rect, float depth, uint32_t width = kStripe) {
            bool bright = true;
            for (uint32_t x = rect.left; x < rect.right; x += width) {
                Add({x, rect.top, std::min(x + width, rect.right), rect.bottom}, depth, bright ? kBright : kDim);
                bright = !bright;
            }
        }

        struct Frame {
            PixelBuffer image;
            size_t problems = 0;  ///< the errors and warnings the frame logged
        };

        /// One frame with @p lens into the back buffer, or into @p target, read back
        Frame Capture(IRenderer& backend, const DepthOfFieldSettings& lens, const IntrusivePtr<IRenderTarget>& target = {}) {
            scene.post.depthOfField = lens;
            const LogRecorder log;
            const auto render = [&] {
                PassDesc pass;
                pass.target = target.Get();
                pass.colorLoadOp = target ? PassLoadOp::Clear : PassLoadOp::Load;
                pass.clearColor = kBlack;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            };
            Frame frame;
            if (target) {
                Optional<CaptureResult> taken;
                backend.BeginFrame(kBlack);
                render();
                backend.RequestTargetCapture(target, [&taken](CaptureResult result) { taken = std::move(result); });
                backend.Present();
                backend.WaitIdle();
                if (taken && taken->has_value()) {
                    frame.image = std::move(taken->value());
                } else {
                    ADD_FAILURE() << "the target was not read back";
                    backend.RequestTargetCapture(target, [](CaptureResult) {});  // the callback must not outlive `taken`
                }
            } else {
                frame.image = CaptureFrame(backend, kBlack, render);
            }
            LogEvent::Flush();
            frame.problems = log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {});
            EXPECT_EQ(frame.problems, 0u);
            return frame;
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    inline int Red(const PixelBuffer& image, uint32_t x, uint32_t y) {
        return ColorAt(image, {x, y})[0];
    }

    /// The span between the darkest and the brightest pixel of the row @p y from @p left to @p right
    inline int Contrast(const PixelBuffer& image, uint32_t y, uint32_t left, uint32_t right) {
        int lowest = 255;
        int highest = 0;
        for (uint32_t x = left; x < right; ++x) {
            lowest = std::min(lowest, Red(image, x, y));
            highest = std::max(highest, Red(image, x, y));
        }
        return highest - lowest;
    }

    /// Every pixel of @p rect of @p got is the one of @p wanted, to @p tolerance levels
    inline void ExpectSameIn(const PixelBuffer& got, const PixelBuffer& wanted, const PixelRect& rect, int tolerance, const char* what) {
        ASSERT_EQ(got.rgba.size(), wanted.rgba.size());
        Differences differences;
        for (uint32_t y = rect.top; y < rect.bottom; ++y) {
            for (uint32_t x = rect.left; x < rect.right; ++x) {
                if (Distance(ColorAt(got, {x, y}), ColorAt(wanted, {x, y})) > tolerance) {
                    differences.Add({x, y}, "differs");
                }
            }
        }
        differences.ExpectNone(what);
    }

    /// Fine stripes and a thin bar in focus before a patterned background behind it: they keep their bytes to the pixel, the background loses
    /// its contrast
    inline void ExpectWhatIsInFocusToStaySharpBeforeABlurredBackground(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddStripes(kWholePicture, kFarDepth);
        const PixelRect object{41, 53, 107, 121};
        const PixelRect bar{201, 23, 204, 171};
        scene.AddStripes(object, kFocus, 2);
        scene.Add(bar, kFocus, 140);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame on = scene.Capture(backend, Lens());

        ExpectSameIn(on.image, off.image, object, 0, "the striped object in focus");
        ExpectSameIn(on.image, off.image, bar, 0, "the thin bar in focus");
        const int before = Contrast(off.image, 205, 120, 300);
        EXPECT_GE(before, 100);
        EXPECT_LT(Contrast(on.image, 205, 120, 300), before / 2) << "the background behind the focus";
    }

    /// A sharp bright object before a uniform background behind the focus gets no halo: the background keeps its colour up to the silhouette
    inline void ExpectNoHaloAroundASharpObject(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(kWholePicture, kFarDepth, 90);
        const PixelRect patch{232, 176, 320, 240};
        scene.AddStripes(patch, kFarDepth - 0.5f);  // a little nearer than the background, which covers the same pixels
        // Edges on even and on odd pixels, and slanted ones: every way an edge can cross a half size texel
        scene.Add({40, 50, 100, 110}, kFocus, 255);
        scene.Add({131, 41, 162, 96}, kFocus, 255);
        scene.Add({70, 140, 130, 200}, kFocus, 255, 0.5f);
        scene.Add({190, 30, 193, 160}, kFocus, 255);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame on = scene.Capture(backend, Lens());

        ExpectSameIn(on.image, off.image, {0, 0, kWidth, 150}, 2, "above the patch");
        ExpectSameIn(on.image, off.image, {0, 150, 210, kHeight}, 2, "left of the patch");
        EXPECT_LT(Contrast(on.image, 210, 250, 300), Contrast(off.image, 210, 250, 300) / 2) << "the effect is on";
    }

    /// A quad before the focus spreads past its silhouette onto a sharp background, and its own edge softens; where its blur does not reach, the
    /// picture is as before
    inline void ExpectWhatIsBeforeTheFocusToSpreadPastItsSilhouette(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(kWholePicture, kFocus, kDim);
        const PixelRect quad{51, 43, 131, 123};
        scene.Add(quad, kNearDepth, kBright);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame on = scene.Capture(backend, Lens());

        const uint32_t middleX = (quad.left + quad.right) / 2;
        const uint32_t middleY = (quad.top + quad.bottom) / 2;
        for (const Spot& outside : {Spot{quad.left - 4, middleY}, Spot{quad.right + 3, middleY}, Spot{middleX, quad.top - 4}, Spot{middleX, quad.bottom + 3}}) {
            SCOPED_TRACE(::testing::Message() << "outside (" << outside.x << ", " << outside.y << ")");
            EXPECT_GT(Red(on.image, outside.x, outside.y), Red(off.image, outside.x, outside.y) + 20);
        }
        for (const Spot& inside : {Spot{quad.left + 2, middleY}, Spot{quad.right - 3, middleY}, Spot{middleX, quad.top + 2}, Spot{middleX, quad.bottom - 3}}) {
            SCOPED_TRACE(::testing::Message() << "inside (" << inside.x << ", " << inside.y << ")");
            EXPECT_LT(Red(on.image, inside.x, inside.y), Red(off.image, inside.x, inside.y) - 10);
        }
        // One soft edge from outside to inside: no trace of the sharp silhouette, as a step or as a dip
        for (const uint32_t row : {quad.top + 2, middleY}) {
            for (uint32_t x = quad.left - 14; x < quad.left + 14; ++x) {
                SCOPED_TRACE(::testing::Message() << "the edge at (" << x << ", " << row << ")");
                const int step = Red(on.image, x + 1, row) - Red(on.image, x, row);
                EXPECT_GE(step, -2);
                EXPECT_LE(step, 20);
            }
        }
        ExpectSameIn(on.image, off.image, {quad.left + 24, quad.top + 24, quad.right - 24, quad.bottom - 24}, 2, "the middle of the quad");
        // Right of and below the quad by more than its blur, which holds the quad's mirror images too
        ExpectSameIn(on.image, off.image, {quad.right + 24, 0, kWidth, kHeight}, 0, "far to the right");
        ExpectSameIn(on.image, off.image, {0, quad.bottom + 24, kWidth, kHeight}, 0, "far below");
    }

    /// The largest blur bounds how far anything spreads, whatever the aperture
    inline void ExpectTheLargestBlurToBoundTheReach(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(kWholePicture, kFocus, kDim);
        const PixelRect quad{51, 43, 131, 123};
        scene.Add(quad, kNearDepth, kBright);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame small = scene.Capture(backend, Lens(10.0f, kFocus, 0.02f));  // 4.8 pixels
        const Scene::Frame large = scene.Capture(backend, Lens(10.0f, kFocus, 0.05f));  // 12 pixels

        const uint32_t middleY = (quad.top + quad.bottom) / 2;
        EXPECT_GT(Red(small.image, quad.right + 2, middleY), Red(off.image, quad.right + 2, middleY) + 10);
        ExpectSameIn(small.image, off.image, {quad.right + 14, 0, kWidth, kHeight}, 0, "beyond the small blur");
        EXPECT_GT(Red(large.image, quad.right + 7, middleY), Red(off.image, quad.right + 7, middleY) + 10);
    }

    /// A wider aperture blurs what is out of focus more
    inline void ExpectALargerApertureToBlurMore(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddStripes(kWholePicture, kFarDepth);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame narrow = scene.Capture(backend, Lens(0.2f));
        const Scene::Frame wide = scene.Capture(backend, Lens(kAperture));

        const int sharp = Contrast(off.image, 120, 60, 260);
        EXPECT_LT(Contrast(narrow.image, 120, 60, 260), sharp - 20);
        EXPECT_GT(Contrast(narrow.image, 120, 60, 260), Contrast(wide.image, 120, 60, 260) + 30);
    }

    /// Moving the focus distance moves what is sharp: of two patterned surfaces the one at that distance keeps its bytes, the other blurs
    inline void ExpectTheFocusDistanceToMoveWhatIsSharp(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddStripes({0, 0, 152, kHeight}, kFocus);
        scene.AddStripes({152, 0, kWidth, kHeight}, kFarDepth);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame front = scene.Capture(backend, Lens(kAperture, kFocus));
        const Scene::Frame back = scene.Capture(backend, Lens(kAperture, kFarDepth));

        const PixelRect left{8, 8, 120, kHeight - 8};
        const PixelRect right{184, 8, kWidth - 8, kHeight - 8};
        ExpectSameIn(front.image, off.image, left, 0, "the near surface in focus");
        EXPECT_LT(Contrast(front.image, 120, right.left, right.right), Contrast(off.image, 120, right.left, right.right) / 2);
        ExpectSameIn(back.image, off.image, right, 0, "the far surface in focus");
        EXPECT_LT(Contrast(back.image, 120, left.left, left.right), Contrast(off.image, 120, left.left, left.right) / 2);
    }

    /// Where nothing is drawn is endlessly far: out of focus, so a blurred surface before it runs softly into it
    inline void ExpectWhereNothingIsToBeBlurredAsEndlesslyFar(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const PixelRect quad{51, 43, 131, 123};
        scene.Add(quad, kFarDepth, kBright);

        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame on = scene.Capture(backend, Lens());

        const uint32_t middleY = (quad.top + quad.bottom) / 2;
        for (const Spot& outside : {Spot{quad.left - 3, middleY}, Spot{quad.right + 2, middleY}}) {
            SCOPED_TRACE(::testing::Message() << "outside (" << outside.x << ", " << outside.y << ")");
            EXPECT_GT(Red(on.image, outside.x, outside.y), Red(off.image, outside.x, outside.y) + 20);
        }
        ExpectSameIn(on.image, off.image, {quad.right + 24, 0, kWidth, kHeight}, 0, "far from the quad");
    }

    /// Turned off again, the effect leaves no trace: the picture is the one of before it was on
    inline void ExpectTheEffectTurnedOffToLeaveThePictureAsItWas(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddStripes(kWholePicture, kFarDepth);
        scene.Add({51, 43, 131, 123}, kNearDepth, kBright);

        const Scene::Frame before = scene.Capture(backend, Off());
        const Scene::Frame on = scene.Capture(backend, Lens());
        const Scene::Frame after = scene.Capture(backend, Off());

        EXPECT_GT(std::abs(Red(on.image, 134, 80) - Red(before.image, 134, 80)), 10);
        ExpectSamePicture(after.image, before.image, 0, "off after on");
    }

    /// The bloom reads the blurred picture: a thin bright bar before the focus spreads so thin that nothing of it is above the threshold any
    /// more, while the sharp one has a halo
    inline void ExpectTheBloomToFollowTheBlurredPicture(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.scene.light.intensity = 8.0f;
        scene.Add(kWholePicture, kFocus, 0);
        scene.Add({100, 40, 102, 200}, kNearDepth, 255);
        BloomSettings halo;
        halo.strength = 1.0f;
        halo.threshold = 4.0f;
        halo.knee = 0.0f;

        const Scene::Frame sharp = scene.Capture(backend, Off());
        const Scene::Frame blurred = scene.Capture(backend, Lens());
        scene.scene.post.bloom = halo;
        const Scene::Frame sharpBloomed = scene.Capture(backend, Off());
        const Scene::Frame blurredBloomed = scene.Capture(backend, Lens());

        EXPECT_GT(Red(sharpBloomed.image, 107, 120), Red(sharp.image, 107, 120) + 20) << "the sharp bar has a halo";
        ExpectSamePicture(blurredBloomed.image, blurred.image, 2, "the blurred bar with and without bloom");
    }

    /// With the 3D picture drawn smaller, and after the size it is drawn at changed, what is in focus stays and the rest blurs
    inline void ExpectAScaledAndAResizedPictureToBlurAsTheWholeOne(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddStripes(kWholePicture, kFarDepth, 16);
        const PixelRect object{40, 52, 120, 132};
        scene.Add(object, kFocus, 140);
        // Away from the edges, which the stretch mixes with what is beside them
        const PixelRect inside{object.left + 4, object.top + 4, object.right - 4, object.bottom - 4};

        scene.scene.renderScale = 0.5f;
        const Scene::Frame off = scene.Capture(backend, Off());
        const Scene::Frame on = scene.Capture(backend, Lens());
        ExpectSameIn(on.image, off.image, inside, 0, "the object in the scaled picture");
        EXPECT_LT(Contrast(on.image, 200, 150, 300), Contrast(off.image, 200, 150, 300) * 3 / 4);

        scene.scene.renderScale = 1.0f;
        const Scene::Frame whole = scene.Capture(backend, Lens());
        // Three quarters of the size, so what is at (x, y) of the back buffer is at three quarters of both there
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(240, 180);
        ASSERT_TRUE(target);
        const Scene::Frame smallOff = scene.Capture(backend, Off(), target);
        const Scene::Frame small = scene.Capture(backend, Lens(), target);
        ExpectSameIn(small.image, smallOff.image, {33, 42, 87, 96}, 0, "the object in the smaller target");
        EXPECT_LT(Contrast(small.image, 150, 112, 225), Contrast(smallOff.image, 150, 112, 225) * 3 / 4);
        const Scene::Frame back = scene.Capture(backend, Lens());
        ExpectSamePicture(back.image, whole.image, 0, "the back buffer after the smaller target");
    }

}  // namespace BECore::Tests::GpuDepthOfField
