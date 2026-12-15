#pragma once

// The bloom of Renderer3D's post chain on pixels. The tests of the GPU backends call these cases, so they expect the same pixels of each;
// every case takes a started backend with a back buffer of GpuHdr::kWidth x kHeight. One small quad of linear value 8 lies off the centre of
// a black picture, so a halo, a flipped row and a wrong half texel in a kernel each show as a pixel of the wrong brightness.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuHdrCases.h>
#include <Common/LogRecorder.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuBloom {

    using GpuHdr::kHeight;
    using GpuHdr::kWidth;

    inline const Color kBlack{0, 0, 0, 255};
    inline constexpr float kQuadValue = 8.0f;
    // The quad covers the pixels 13 to 18 of both axes: its edges lie on pixel borders, so no pixel is half covered and the picture is the same
    // on every backend
    inline constexpr int kQuadFirst = 13;
    inline constexpr int kQuadLast = 18;
    inline constexpr float kCameraDistance = 8.0f;
    inline constexpr float kCameraFovY = 0.8f;
    // Between the pixels the cases read for a halo and for its mirror images
    inline constexpr float kRectX = 28.0f;
    inline constexpr float kRectY = 36.0f;
    inline constexpr float kRectWidth = 10.0f;
    inline constexpr float kRectHeight = 8.0f;
    inline const Color kRectColor{220, 120, 30, 255};

    /// What the cases ask of the chain unless they say otherwise: a few levels keep the halo's reach below the distance of the quad to its mirror images
    inline BloomSettings Halo(float strength, uint32_t levels = 2) {
        BloomSettings bloom;
        bloom.strength = strength;
        bloom.levels = levels;
        return bloom;
    }

    /// A device that has no float target draws the picture straight and no bloom, which the cases cannot tell from a failure: it is one
    [[nodiscard]] inline bool DrawsIntoFloatTargets(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        return gpu != nullptr && gpu->SupportsColorFormat(ColorFormat::Rgba16Float);
    }

    /// One quad of linear value 8 (a white face of a sun of that intensity) in front of a camera, drawn by a Renderer3D the case keeps
    struct Scene {
        explicit Scene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            scene.camera.position = Vec3{0.0f, 0.0f, kCameraDistance};
            scene.camera.fovYRadians = kCameraFovY;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.light.intensity = kQuadValue;
            scene.ambient.intensity = 0.0f;
            // The plane of the quad is kCameraDistance away: the world size of a pixel there, and the pixel border (x, y) as a point of the plane
            const float pixel = 2.0f * kCameraDistance * std::tan(kCameraFovY * 0.5f) / static_cast<float>(kHeight);
            const auto worldX = [&](float border) { return (border - static_cast<float>(kWidth) * 0.5f) * pixel; };
            const auto worldY = [&](float border) { return (static_cast<float>(kHeight) * 0.5f - border) * pixel; };
            const float first = static_cast<float>(kQuadFirst);
            const float end = static_cast<float>(kQuadLast + 1);
            const Vec3 center{worldX((first + end) * 0.5f), worldY((first + end) * 0.5f), 0.0f};
            const float half = (end - first) * 0.5f * pixel;
            scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, Color{255, 255, 255, 255}}, Mat4::Translation(center) * Mat4::Scale(Vec3{half, half, 1.0f})});
            scene.post.tonemap = Tonemap::Aces;
            scene.post.exposure = 1.0f;
        }

        /// One frame on black: the 3D pass, then a 2D rect away from the quad
        PixelBuffer Capture(IRenderer& backend, const BloomSettings& bloom) {
            scene.post.bloom = bloom;
            return CaptureFrame(backend, kBlack, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
                backend.DrawFilledRect(kRectX, kRectY, kRectWidth, kRectHeight, kRectColor);
            });
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    /// A pixel of the picture
    struct Spot {
        uint32_t x = 0;
        uint32_t y = 0;

        [[nodiscard]] Spot Mirrored(bool inX, bool inY) const {
            return {inX ? kWidth - 1 - x : x, inY ? kHeight - 1 - y : y};
        }
    };

    inline constexpr uint32_t kQuadMiddle = (kQuadFirst + kQuadLast) / 2;

    inline Spot Center() {
        return {kQuadMiddle, kQuadMiddle};
    }

    /// The pixels on a line through the quad's middle, @p distance pixels beyond its edge (1 is the pixel next to it); Left and Right are mirror
    /// images of each other about the quad, so are Above and Below
    inline Spot Left(uint32_t distance) {
        return {kQuadFirst - distance, kQuadMiddle};
    }
    inline Spot Right(uint32_t distance) {
        return {kQuadLast + distance, kQuadMiddle};
    }
    inline Spot Above(uint32_t distance) {
        return {kQuadMiddle, kQuadFirst - distance};
    }
    inline Spot Below(uint32_t distance) {
        return {kQuadMiddle, kQuadLast + distance};
    }

    /// The red channel of a pixel of a grey halo: what the tonemap makes of the colour is the same in each channel on black
    inline int Level(const PixelBuffer& image, const Spot& at) {
        const size_t offset = (static_cast<size_t>(at.y) * image.width + at.x) * kPixelChannels;
        if (at.x >= image.width || at.y >= image.height || offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << at.x << ", " << at.y << ") in an image of " << image.width << " x " << image.height;
            return -1;
        }
        return image.rgba[offset];
    }

    /// The 2D rect is drawn after the 3D pass and its post chain: neither the halo nor the tonemap reaches it
    inline void ExpectTheRectUntouched(const PixelBuffer& image) {
        ExpectPixel(image, static_cast<uint32_t>(kRectX) + 2, static_cast<uint32_t>(kRectY) + 2, kRectColor);
        ExpectPixel(image, static_cast<uint32_t>(kRectX + kRectWidth) - 2, static_cast<uint32_t>(kRectY + kRectHeight) - 2, kRectColor);
    }

    /// The picture on black with the 3D pass bloomed by @p bloom, as a case sees it: the log of the frame is kept to tell whether the chain warned
    struct Frame {
        Frame(IRenderer& backend, Scene& scene, const BloomSettings& bloom) {
            const LogRecorder log;
            image = scene.Capture(backend, bloom);
            LogEvent::Flush();
            problems = log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {});
        }

        PixelBuffer image;
        size_t problems = 0;  ///< the errors and warnings the frame logged: a bloom the chain could not make is one warning
    };

    /// Black stays what the tonemap makes of black (a pixel at most this far from 0)
    inline constexpr int kDark = 2;

    inline void ExpectDark(const PixelBuffer& image, const Spot& at, const char* what) {
        EXPECT_LE(Level(image, at), kDark) << what << " (" << at.x << ", " << at.y << ")";
    }

    /// Without bloom the pixels beside the quad are black; with it they are lit, and the picture's mirror images of them are not
    inline void ExpectTheHaloToLieAroundTheQuadOnly(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Frame off(backend, scene, Halo(0.0f));
        const Frame on(backend, scene, Halo(1.0f));
        EXPECT_EQ(on.problems, 0u);

        struct Ring {
            Spot at;
            int lowest;  ///< about half of what the first run measured: the halo is clearly there, and a wrong weight of a kernel is not hidden
        };
        const Array<Ring, 8> ring{Ring{Left(3), 110}, Ring{Right(3), 110}, Ring{Above(3), 110}, Ring{Below(3), 110}, Ring{Left(5), 80}, Ring{Right(5), 80}, Ring{Above(5), 80}, Ring{Below(5), 80}};
        EXPECT_GE(Level(off.image, Center()), 200) << "the quad is drawn";
        for (const Ring& spot : ring) {
            SCOPED_TRACE(::testing::Message() << "(" << spot.at.x << ", " << spot.at.y << ")");
            ExpectDark(off.image, spot.at, "without bloom");
            EXPECT_GE(Level(on.image, spot.at), spot.lowest) << "with bloom";
        }
        // Where a flipped row or column, or a half texel too many, would put the halo; Below is left out for a flip in y, which lands in the halo itself
        for (const Spot& spot : {Left(3), Right(3), Above(3), Left(5), Right(5), Above(5)}) {
            ExpectDark(on.image, spot.Mirrored(true, false), "mirrored in x");
            ExpectDark(on.image, spot.Mirrored(false, true), "mirrored in y");
            ExpectDark(on.image, spot.Mirrored(true, true), "mirrored in both");
        }
        ExpectDark(on.image, Spot{kWidth - 1, kHeight - 1}, "the far corner");
        ExpectTheRectUntouched(on.image);
    }

    /// The halo gets weaker with the distance, the same on both sides of the quad, and a stronger bloom is brighter without darkening the quad
    inline void ExpectTheHaloToFallOffAndToFollowTheStrength(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Frame one(backend, scene, Halo(1.0f));
        const Frame two(backend, scene, Halo(2.0f));

        const int near = Level(one.image, Left(3));
        const int mid = Level(one.image, Left(8));
        EXPECT_GT(near, mid + 50);
        EXPECT_GT(mid, kDark);
        ExpectDark(one.image, Spot{kWidth - 1, kHeight - 1}, "the far corner");

        for (const uint32_t distance : {3u, 8u}) {
            SCOPED_TRACE(::testing::Message() << "distance " << distance);
            EXPECT_NEAR(Level(one.image, Left(distance)), Level(one.image, Right(distance)), kPixelTolerance);
            EXPECT_NEAR(Level(one.image, Above(distance)), Level(one.image, Below(distance)), kPixelTolerance);
            EXPECT_NEAR(Level(one.image, Left(distance)), Level(one.image, Above(distance)), kPixelTolerance);
        }
        EXPECT_GT(Level(two.image, Left(8)), Level(one.image, Left(8)) + 10);
        EXPECT_GT(Level(two.image, Left(6)), Level(one.image, Left(6)) + 10);
        EXPECT_GE(Level(two.image, Center()), Level(one.image, Center()) - kPixelTolerance);
    }

    /// A threshold above the quad's brightness passes nothing: the picture is the one of a chain with the bloom off, pixel for pixel
    inline void ExpectAThresholdAboveTheSceneToLeaveThePictureAsItIs(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        const Frame off(backend, scene, Halo(0.0f));
        BloomSettings high = Halo(1.0f);
        high.threshold = 20.0f;
        const Frame filtered(backend, scene, high);
        EXPECT_EQ(filtered.problems, 0u);

        ASSERT_EQ(off.image.rgba.size(), filtered.image.rgba.size());
        size_t different = 0;
        for (size_t i = 0; i < off.image.rgba.size(); ++i) {
            different += std::abs(static_cast<int>(off.image.rgba[i]) - static_cast<int>(filtered.image.rgba[i])) > kPixelTolerance ? 1 : 0;
        }
        EXPECT_EQ(different, 0u) << "channels that differ from the picture without bloom";
    }

    /// One level and the most levels both draw a halo and log nothing; the 2D rect after the pass keeps its colour
    inline void ExpectTheLevelCountToChangeTheReachNotTheValidity(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        for (const uint32_t levels : {1u, 8u}) {
            SCOPED_TRACE(::testing::Message() << "levels " << levels);
            const Frame frame(backend, scene, Halo(1.0f, levels));
            EXPECT_EQ(frame.problems, 0u);
            EXPECT_GE(Level(frame.image, Left(3)), 110);
            EXPECT_GE(Level(frame.image, Right(3)), 110);
            ExpectTheRectUntouched(frame.image);
        }
        // More levels reach farther
        const Frame oneLevel(backend, scene, Halo(1.0f, 1));
        const Frame eightLevels(backend, scene, Halo(1.0f, 8));
        EXPECT_GT(Level(eightLevels.image, Left(11)), Level(oneLevel.image, Left(11)) + 10);
    }

}  // namespace BECore::Tests::GpuBloom
