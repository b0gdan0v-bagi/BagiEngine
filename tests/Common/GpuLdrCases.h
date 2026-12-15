#pragma once

// The LDR steps of Renderer3D's post chain (the colour table, the vignette, FXAA) on pixels. The tests of the GPU backends call these cases,
// so they expect the same pixels of each; every case takes a started backend with a back buffer of GpuHdr::kWidth x kHeight. A lit square
// turned 45 degrees about the view axis sits in the middle of a plain picture: a diamond, so the picture is symmetric under both mirrors, and
// its edges are the staircase FXAA has to smooth. No pixel centre lies on an edge, so every backend rasterises the same pixels.

#include <BECore/Format/Format.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuHdrCases.h>
#include <Common/LogRecorder.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuLdr {

    using GpuHdr::kHeight;
    using GpuHdr::kWidth;

    inline constexpr float kCameraDistance = 8.0f;
    inline constexpr float kCameraFovY = 0.8f;
    inline constexpr float kSunIntensity = 1.5f;
    inline const Color kTint{255, 200, 120, 255};
    // The diamond's distance from the middle to a corner, in pixels (|dx| + |dy| of a pixel centre): not a whole number, so no centre is on an edge
    inline constexpr float kDiamondReach = 12.5f;
    inline constexpr float kQuarterTurn = 0.7853982f;
    // The corner of the picture, away from the diamond, where the 2D rect is drawn when a case asks for it
    inline constexpr float kRectX = 50.0f;
    inline constexpr float kRectY = 4.0f;
    inline constexpr float kRectWidth = 8.0f;
    inline constexpr float kRectHeight = 6.0f;
    inline const Color kRectColor{220, 120, 30, 255};

    /// The size of the colour tables of the cases: N x N x N colours as a strip of 256 x 16
    inline constexpr uint32_t kLutSize = 16;
    inline constexpr int kLutStep = 255 / static_cast<int>(kLutSize - 1);

    /// A device that has no float target draws the picture straight and none of the steps, which the cases cannot tell from a failure: it is one
    [[nodiscard]] inline bool DrawsIntoFloatTargets(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        return gpu != nullptr && gpu->SupportsColorFormat(ColorFormat::Rgba16Float);
    }

    /// A pixel of the picture and what it shows
    struct Spot {
        uint32_t x = 0;
        uint32_t y = 0;

        [[nodiscard]] Spot Mirrored(bool inX, bool inY) const {
            return {inX ? kWidth - 1 - x : x, inY ? kHeight - 1 - y : y};
        }
    };

    using Rgb = Array<int, 3>;

    inline Rgb ColorAt(const PixelBuffer& image, const Spot& at) {
        const size_t offset = (static_cast<size_t>(at.y) * image.width + at.x) * kPixelChannels;
        if (at.x >= image.width || at.y >= image.height || offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << at.x << ", " << at.y << ") in an image of " << image.width << " x " << image.height;
            return {};
        }
        return {image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2]};
    }

    /// The largest difference of a channel
    inline int Distance(const Rgb& a, const Rgb& b) {
        return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
    }

    inline Spot Middle() {
        return {kWidth / 2, kHeight / 2};
    }

    /// Where a pixel is in the diamond's measure: its centre's |dx| + |dy| from the middle of the picture
    inline float Reach(uint32_t x, uint32_t y) {
        return std::abs(static_cast<float>(x) + 0.5f - static_cast<float>(kWidth) * 0.5f) + std::abs(static_cast<float>(y) + 0.5f - static_cast<float>(kHeight) * 0.5f);
    }

    /// What a case asks of the chain
    struct Steps {
        LdrSettings ldr;
        BloomSettings bloom;
        bool rect = false;  ///< a 2D rect after the pass: no step reaches it
    };

    /// The diamond in front of a camera, drawn by a Renderer3D the case keeps across its pictures
    struct Scene {
        explicit Scene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            scene.camera.position = Vec3{0.0f, 0.0f, kCameraDistance};
            scene.camera.fovYRadians = kCameraFovY;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.light.intensity = kSunIntensity;
            scene.ambient.intensity = 0.0f;
            // The plane of the quad is kCameraDistance away: the world size of a pixel there
            const float pixel = 2.0f * kCameraDistance * std::tan(kCameraFovY * 0.5f) / static_cast<float>(kHeight);
            const float half = kDiamondReach / std::sqrt(2.0f) * pixel;
            scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, kTint}, Mat4::RotationZ(kQuarterTurn) * Mat4::Scale(Vec3{half, half, 1.0f})});
            scene.post.tonemap = Tonemap::Aces;
            scene.post.exposure = 1.0f;
        }

        /// One frame on the plain background: the 3D pass with the steps, then the rect when asked. The log of the frame is kept to tell whether the
        /// chain warned
        struct Frame {
            PixelBuffer image;
            size_t problems = 0;  ///< the errors and warnings the frame logged: a chain the device could not make is one warning
        };

        Frame Capture(IRenderer& backend, const Steps& steps) {
            scene.post.ldr = steps.ldr;
            scene.post.bloom = steps.bloom;
            const LogRecorder log;
            Frame frame;
            frame.image = CaptureFrame(backend, GpuHdr::kBackground, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
                if (steps.rect) {
                    backend.DrawFilledRect(kRectX, kRectY, kRectWidth, kRectHeight, kRectColor);
                }
            });
            LogEvent::Flush();
            frame.problems = log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {});
            return frame;
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    inline LdrSettings Fxaa() {
        LdrSettings ldr;
        ldr.fxaa = true;
        return ldr;
    }

    inline LdrSettings Vignette(float strength, float radius = 0.5f) {
        LdrSettings ldr;
        ldr.vignette.strength = strength;
        ldr.vignette.radius = radius;
        return ldr;
    }

    inline LdrSettings Grade(const IntrusivePtr<ITexture>& lut, float strength = 1.0f) {
        LdrSettings ldr;
        ldr.grade.lut = lut;
        ldr.grade.strength = strength;
        return ldr;
    }

    /// A table of kLutSize^3 colours: @p colorOf gets the node (red, green, blue, each 0 to kLutSize - 1) and gives the bytes of its colour.
    /// Slice = blue, x in a slice = red, row = green with row 0 (the first of the file) green 0
    template <typename TColorOf>
    inline IntrusivePtr<ITexture> MakeLut(IRenderer& backend, TColorOf colorOf) {
        const uint32_t width = kLutSize * kLutSize;
        Vector<uint8_t> rgba(static_cast<size_t>(width) * kLutSize * kPixelChannels, 255);
        for (uint32_t blue = 0; blue < kLutSize; ++blue) {
            for (uint32_t green = 0; green < kLutSize; ++green) {
                for (uint32_t red = 0; red < kLutSize; ++red) {
                    const Rgb color = colorOf(static_cast<int>(red), static_cast<int>(green), static_cast<int>(blue));
                    const size_t offset = (static_cast<size_t>(green) * width + blue * kLutSize + red) * kPixelChannels;
                    for (size_t channel = 0; channel < 3; ++channel) {
                        rgba[offset + channel] = static_cast<uint8_t>(color[channel]);
                    }
                }
            }
        }
        IntrusivePtr<ITexture> texture = backend.CreateDataTexture(rgba.data(), width, kLutSize);
        EXPECT_TRUE(texture);
        return texture;
    }

    /// (red, green, blue) becomes (green, blue, red): exact under the trilinear lookup, and it tells the axes of the strip apart
    inline IntrusivePtr<ITexture> MakeSwapLut(IRenderer& backend) {
        return MakeLut(backend, [](int red, int green, int blue) { return Rgb{green * kLutStep, blue * kLutStep, red * kLutStep}; });
    }

    inline IntrusivePtr<ITexture> MakeInvertLut(IRenderer& backend) {
        return MakeLut(backend, [](int red, int green, int blue) { return Rgb{255 - red * kLutStep, 255 - green * kLutStep, 255 - blue * kLutStep}; });
    }

    /// Counts the pixels that differ and names the first, so a failing case is not a screen of lines
    class Differences {
    public:
        void Add(const Spot& at, const char* what) {
            if (_count++ == 0) {
                _first = Format("{} at ({}, {})", what, at.x, at.y);
            }
        }

        [[nodiscard]] size_t Count() const {
            return _count;
        }

        void ExpectNone(const char* what) const {
            EXPECT_EQ(_count, 0u) << what << ": " << _count << " pixels, the first " << _first.c_str();
        }

    private:
        size_t _count = 0;
        String _first;
    };

    /// Every pixel of @p got is within @p tolerance of @p wanted
    inline void ExpectSamePicture(const PixelBuffer& got, const PixelBuffer& wanted, int tolerance, const char* what) {
        ASSERT_EQ(got.rgba.size(), wanted.rgba.size());
        Differences differences;
        for (uint32_t y = 0; y < got.height; ++y) {
            for (uint32_t x = 0; x < got.width; ++x) {
                if (Distance(ColorAt(got, {x, y}), ColorAt(wanted, {x, y})) > tolerance) {
                    differences.Add({x, y}, "differs");
                }
            }
        }
        differences.ExpectNone(what);
    }

    inline void ExpectColor(const PixelBuffer& image, const Spot& at, const Rgb& wanted, int tolerance, const char* what) {
        const Rgb got = ColorAt(image, at);
        EXPECT_LE(Distance(got, wanted), tolerance) << what << " (" << at.x << ", " << at.y << "): got (" << got[0] << ", " << got[1] << ", " << got[2] << "), wanted (" << wanted[0] << ", "
                                                    << wanted[1] << ", " << wanted[2] << ")";
    }

    /// The 2D rect is drawn after the 3D pass and its post chain: no step reaches it
    inline void ExpectTheRectUntouched(const PixelBuffer& image) {
        ExpectPixel(image, static_cast<uint32_t>(kRectX) + 2, static_cast<uint32_t>(kRectY) + 2, kRectColor);
        ExpectPixel(image, static_cast<uint32_t>(kRectX + kRectWidth) - 2, static_cast<uint32_t>(kRectY + kRectHeight) - 2, kRectColor);
    }

    // FXAA

    /// Away from an edge nothing changes; on the edges there are pixels of a value in between that the staircase did not have, none brighter or darker
    /// than the two sides; and the picture is as symmetric as the diamond is, so no tap or row is on one side only
    inline void ExpectFxaaToSmoothTheEdgesOnly(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Scene::Frame plain = scene.Capture(backend, Steps{});
        const Scene::Frame smooth = scene.Capture(backend, Steps{Fxaa(), {}, false});
        EXPECT_EQ(smooth.problems, 0u);
        ASSERT_EQ(plain.image.rgba.size(), smooth.image.rgba.size());

        const Rgb inside = ColorAt(plain.image, Middle());
        const Rgb outside = ColorAt(plain.image, {2, 2});
        ASSERT_GT(Distance(inside, outside), 40) << "the diamond is told from its background";

        // A diagonal tap reaches one pixel across both axes, so a pixel three steps from the edge in |dx| + |dy| cannot see it
        Differences moved;
        Differences overshoot;
        Differences asymmetric;
        size_t blendedPlain = 0;
        size_t blended = 0;
        for (uint32_t y = 0; y < kHeight; ++y) {
            for (uint32_t x = 0; x < kWidth; ++x) {
                const Spot at{x, y};
                const Rgb was = ColorAt(plain.image, at);
                const Rgb now = ColorAt(smooth.image, at);
                if (std::abs(Reach(x, y) - kDiamondReach) > 3.0f && Distance(was, now) > kPixelTolerance) {
                    moved.Add(at, "an area away from the edge changed");
                }
                for (size_t channel = 0; channel < 3; ++channel) {
                    const int low = std::min(inside[channel], outside[channel]) - kPixelTolerance;
                    const int high = std::max(inside[channel], outside[channel]) + kPixelTolerance;
                    if (now[channel] < low || now[channel] > high) {
                        overshoot.Add(at, "a channel outside the two sides");
                    }
                }
                blendedPlain += Distance(was, inside) > kPixelTolerance && Distance(was, outside) > kPixelTolerance ? 1 : 0;
                blended += Distance(now, inside) > kPixelTolerance && Distance(now, outside) > kPixelTolerance ? 1 : 0;
                for (const Spot& mirror : {at.Mirrored(true, false), at.Mirrored(false, true), at.Mirrored(true, true)}) {
                    if (Distance(now, ColorAt(smooth.image, mirror)) > kPixelTolerance) {
                        asymmetric.Add(at, "differs from its mirror image");
                    }
                }
            }
        }
        moved.ExpectNone("fxaa");
        overshoot.ExpectNone("fxaa");
        asymmetric.ExpectNone("fxaa");
        EXPECT_EQ(blendedPlain, 0u) << "the staircase has only the two values";
        // About half of what the first run measured: the edges are smoothed clearly, and a blend that only touches a few pixels is not enough
        EXPECT_GE(blended, 50u) << "pixels of a value in between along the four edges";
    }

    // The colour table

    /// The strip's axes (x is red, rows are green from the top, slices are blue) by a table that swaps the channels, the strength as a mix with the
    /// picture, a strength 0 as no table, and a second table that inverts
    inline void ExpectATableToMapTheColours(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Scene::Frame plain = scene.Capture(backend, Steps{});
        const IntrusivePtr<ITexture> swap = MakeSwapLut(backend);
        const IntrusivePtr<ITexture> invert = MakeInvertLut(backend);
        ASSERT_TRUE(swap && invert);

        const Scene::Frame swapped = scene.Capture(backend, Steps{Grade(swap), {}, false});
        const Scene::Frame halved = scene.Capture(backend, Steps{Grade(swap, 0.5f), {}, false});
        const Scene::Frame none = scene.Capture(backend, Steps{Grade(swap, 0.0f), {}, false});
        const Scene::Frame inverted = scene.Capture(backend, Steps{Grade(invert), {}, false});
        EXPECT_EQ(swapped.problems + halved.problems + none.problems + inverted.problems, 0u);

        // The inside, the background, a pixel on the staircase and a corner of the diamond's bounding box
        const Array<Spot, 4> spots{Middle(), Spot{2, 2}, Spot{38, 29}, Spot{kWidth / 2, kHeight / 2 - 10}};
        for (const Spot& at : spots) {
            SCOPED_TRACE(::testing::Message() << "(" << at.x << ", " << at.y << ")");
            const Rgb was = ColorAt(plain.image, at);
            const Rgb turned{was[1], was[2], was[0]};
            ExpectColor(swapped.image, at, turned, kPixelTolerance, "swapped");
            ExpectColor(halved.image, at, Rgb{(was[0] + turned[0]) / 2, (was[1] + turned[1]) / 2, (was[2] + turned[2]) / 2}, kPixelTolerance + 1, "half of the table");
            ExpectColor(inverted.image, at, Rgb{255 - was[0], 255 - was[1], 255 - was[2]}, kPixelTolerance, "inverted");
        }
        EXPECT_GT(Distance(ColorAt(plain.image, Middle()), ColorAt(swapped.image, Middle())), 20) << "the table changes the picture";
        EXPECT_GT(Distance(ColorAt(plain.image, Spot{2, 2}), ColorAt(swapped.image, Spot{2, 2})), 20);
        ExpectSamePicture(none.image, plain.image, kPixelTolerance, "a table of strength 0");
    }

    // The vignette

    /// The factor of the vignette at a pixel: the shader's formula written again, in linear light
    inline float VignetteFactor(const Spot& at, float strength, float radius) {
        const float aspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);
        const float u = (static_cast<float>(at.x) + 0.5f) / static_cast<float>(kWidth) - 0.5f;
        const float v = (static_cast<float>(at.y) + 0.5f) / static_cast<float>(kHeight) - 0.5f;
        const float distance = std::hypot(u * aspect, v) / std::hypot(0.5f * aspect, 0.5f);
        const float t = std::clamp((distance - radius) / std::max(1.0f - radius, 1e-5f), 0.0f, 1.0f);
        return 1.0f - strength * t * t * (3.0f - 2.0f * t);
    }

    /// The picture without the vignette, darkened in linear light by the formula
    inline Rgb Vignetted(const Rgb& color, float factor) {
        const Vec4 linear = ColorToLinear(Color{static_cast<uint8_t>(color[0]), static_cast<uint8_t>(color[1]), static_cast<uint8_t>(color[2]), 255});
        return {LinearToSrgb(linear.x * factor), LinearToSrgb(linear.y * factor), LinearToSrgb(linear.z * factor)};
    }

    /// The middle is as it was, the four corners are alike and darker than what lies nearer, the short edges are brighter than the long ones (a
    /// circle on the screen, not an ellipse), and a pixel is the formula's factor of the picture without the vignette
    inline void ExpectTheVignetteToDarkenTheCorners(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Scene::Frame plain = scene.Capture(backend, Steps{});
        const Scene::Frame dark = scene.Capture(backend, Steps{Vignette(1.0f), {}, false});
        EXPECT_EQ(dark.problems, 0u);

        ExpectColor(dark.image, Middle(), ColorAt(plain.image, Middle()), kPixelTolerance, "the middle");
        const Rgb corner = ColorAt(dark.image, {0, 0});
        for (const Spot& at : {Spot{kWidth - 1, 0}, Spot{0, kHeight - 1}, Spot{kWidth - 1, kHeight - 1}}) {
            ExpectColor(dark.image, at, corner, kPixelTolerance, "a corner as dark as the first");
        }
        // The corner is nearly black and the background three quarters of the way to it is not
        const Spot nearer{8, 6};
        EXPECT_GT(ColorAt(dark.image, nearer)[2], corner[2] + 30);
        EXPECT_LT(ColorAt(dark.image, nearer)[2], ColorAt(plain.image, nearer)[2] - 20);
        EXPECT_GT(ColorAt(dark.image, {kWidth / 2, 1})[2], ColorAt(dark.image, {1, kHeight / 2})[2] + 20) << "the middle of the top is brighter than the middle of the left";

        Differences formula;
        for (const Spot& at : {Spot{8, 6}, Spot{20, 4}, Spot{4, 20}, Spot{kWidth / 2, 1}, Spot{1, kHeight / 2}, Spot{kWidth - 5, kHeight - 3}, Spot{40, 36}, Spot{0, 0}, Spot{26, 18}}) {
            if (Distance(ColorAt(dark.image, at), Vignetted(ColorAt(plain.image, at), VignetteFactor(at, 1.0f, 0.5f))) > kPixelTolerance + 1) {
                formula.Add(at, "not the factor of the formula");
            }
        }
        formula.ExpectNone("vignette");
    }

    // All together

    /// Every step and the bloom in one frame draw with no error or warning, the 2D rect after the pass keeps its colour, and the picture is neither
    /// the plain one nor the one with a single step
    inline void ExpectAllTheStepsToDrawTogether(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const IntrusivePtr<ITexture> swap = MakeSwapLut(backend);
        ASSERT_TRUE(swap);
        Steps all;
        all.ldr = Grade(swap);
        all.ldr.fxaa = true;
        all.ldr.vignette.strength = 0.5f;
        all.bloom.strength = 1.0f;
        all.bloom.threshold = 0.5f;
        all.rect = true;
        const Scene::Frame plain = scene.Capture(backend, Steps{{}, {}, true});
        const Scene::Frame together = scene.Capture(backend, all);
        EXPECT_EQ(together.problems, 0u);
        ExpectTheRectUntouched(together.image);
        ExpectTheRectUntouched(plain.image);
        EXPECT_GT(Distance(ColorAt(together.image, Middle()), ColorAt(plain.image, Middle())), 20) << "the table is in the picture";
        // The vignette darkens the far corner, which no rect covers
        EXPECT_LT(ColorAt(together.image, {0, kHeight - 1})[2], ColorAt(plain.image, {0, kHeight - 1})[2]);
    }

    /// A step turned off in a later frame of the same renderer leaves the picture of a chain that never had it
    inline void ExpectAStepTurnedOffToLeaveNoTrace(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Scene::Frame plain = scene.Capture(backend, Steps{});
        const Scene::Frame smooth = scene.Capture(backend, Steps{Fxaa(), {}, false});
        const Scene::Frame again = scene.Capture(backend, Steps{});
        EXPECT_EQ(smooth.problems + again.problems, 0u);
        ExpectSamePicture(again.image, plain.image, kPixelTolerance, "the picture after fxaa went off");
        Differences smoothed;
        for (uint32_t y = 0; y < kHeight; ++y) {
            for (uint32_t x = 0; x < kWidth; ++x) {
                if (Distance(ColorAt(smooth.image, {x, y}), ColorAt(plain.image, {x, y})) > kPixelTolerance) {
                    smoothed.Add({x, y}, "smoothed");
                }
            }
        }
        // Fxaa did change something, so the equality above is not that of two pictures without it
        EXPECT_NE(smoothed.Count(), 0u);
    }

}  // namespace BECore::Tests::GpuLdr
