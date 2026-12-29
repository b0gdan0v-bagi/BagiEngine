#pragma once

// The shadow pictures of the depth-only pass, of depth sampling and of Renderer3D on a GPU backend. The tests of the backends call them, so
// they expect the same pixels of each: every case takes a started backend with a back buffer of the size its constants name.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuLook.h>
#include <Common/GpuQuads.h>
#include <Common/GpuSingleDraw.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests::GpuShadow {

    inline constexpr uint32_t kSize = 64;
    // Half the output: with the light's matrix of the Receiver a texel of it is a pixel
    inline constexpr uint32_t kMapSize = kSize / 2;
    inline constexpr uint32_t kShadowSlot = 1;
    inline constexpr float kAmbient = 0.2f;
    inline constexpr float kLight = 0.6f;
    inline constexpr float kBias = 0.02f;
    inline constexpr float kLambert = 0.8f;
    inline constexpr float kReceiverDepth = 0.5f;
    inline constexpr float kOccluderDepth = 0.25f;
    inline constexpr float kLit = 1.0f;
    inline constexpr float kShadowed = 0.0f;

    inline const Color kBackground{40, 90, 200, 255};

    /// The grey a white surface at the angle @p lambert to the light shows when the share @p lit of the directional light reaches it
    inline Color Shade(float lit, float lambert = kLambert) {
        const uint8_t value = LinearToSrgb(kAmbient + kLight * lambert * lit);
        return {value, value, value, 255};
    }

    /// A white quad over the whole output, drawn with the shadowed lit pipeline. The camera is clip space itself; the light sees it twice
    /// as large, so the shadow map covers the middle half of the output each way.
    struct Receiver {
        Receiver(IRenderer& backend, IGpuDevice& gpu) : device(gpu), quad(Mesh::Create(gpu, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, kReceiverDepth))), screenDepth(gpu.CreateDepthTexture(kSize, kSize)) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(GpuSingleDraw::MakeSingleShadowedLitPipelineDesc());
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            if (made) {
                pipeline = std::move(*made);
            }
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            white = backend.CreateTexture(pixel.data(), 1, 1);

            constants.lit.viewProjection = Mat4::Identity();
            constants.lit.lightColor = Vec4(kLight, kLight, kLight, 1.0f);
            constants.lit.ambientColor = Vec4(kAmbient, kAmbient, kAmbient, 1.0f);
            constants.lightViewProjection = Mat4::Scale(Vec3{2.0f, 2.0f, 1.0f});
            SetLambert(kLambert);
        }

        /// Turns the light: the quad faces the camera
        void SetLambert(float lambert) {
            constants.lit.lightDirection = Vec4(std::sqrt(1.0f - lambert * lambert), 0.0f, lambert, 0.0f);
        }

        /// Inside an open pass, with a depth attachment
        void Draw(IGpuDepthTexture& map) {
            constants.shadowParams = Vec4(1.0f / static_cast<float>(map.GetWidth()), kBias, 0.0f, 0.0f);
            device.SetPipeline(*pipeline);
            device.SetConstants(ConstantsSlot::Frame, BytesOf(constants));
            const GpuSingleDraw::SingleDrawConstants draw{Mat4::Identity(), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};
            device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
            device.SetVertexBuffer(quad->GetVertexBuffer());
            device.SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
            device.SetTexture(0, *white);
            device.SetDepthTexture(kShadowSlot, map);
            device.DrawIndexed(quad->IndexCount(), 0, 0);
        }

        /// A pass over the output that draws the quad under @p map
        void Paint(IGpuDepthTexture& map) {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            pass.depth = PassDepth{screenDepth.Get(), PassLoadOp::Clear, 1.0f};
            device.BeginPass(pass);
            Draw(map);
            device.EndPass();
        }

        IGpuDevice& device;
        IntrusivePtr<Mesh> quad;
        IntrusivePtr<IGpuDepthTexture> screenDepth;
        IntrusivePtr<IGpuPipeline> pipeline;
        IntrusivePtr<ITexture> white;
        ShadowedFrameConstants constants;
    };

    /// An occluder over the top left quarter of the map, which the Receiver shows left of and above the middle of the output
    inline IntrusivePtr<Mesh> TopLeftOccluder(IGpuDevice& device) {
        return Mesh::Create(device, QuadData(-1.0f, 0.0f, 0.0f, 1.0f, kOccluderDepth));
    }

    inline void ExpectTopLeftShadow(const PixelBuffer& image) {
        ExpectPixel(image, 24, 24, Shade(kShadowed));
        // The other quarters of the map: a flipped axis puts the shadow into one of them
        ExpectPixel(image, 40, 24, Shade(kLit));
        ExpectPixel(image, 24, 40, Shade(kLit));
        ExpectPixel(image, 40, 40, Shade(kLit));
        // Outside the map, the corner next to the occluder too: a clamped sample would find it there
        ExpectPixel(image, 8, 8, Shade(kLit));
        ExpectPixel(image, 56, 8, Shade(kLit));
        ExpectPixel(image, 8, 56, Shade(kLit));
        ExpectPixel(image, 56, 56, Shade(kLit));
    }

    inline constexpr uint32_t kSceneWidth = 256;
    inline constexpr uint32_t kSceneHeight = 192;
    inline constexpr float kFloorHalf = 4.0f;
    inline constexpr float kFloorThickness = 0.2f;
    inline constexpr float kCubeHalf = 0.5f;
    inline const Vec3 kCubeCenter{0.0f, 1.5f, 0.0f};
    inline const Vec3 kCovered{0.5f, 0.5f, 0.0f};  // the middle of what the shadow map covers
    inline constexpr float kCoveredRadius = 4.0f;
    inline constexpr uint32_t kSceneMapSize = 512;
    // World units: how far from the outline of the predicted shadow a floor pixel has to be for the case to judge it
    inline constexpr float kOutlineMargin = 0.12f;
    // Of the half size of the floor and of the radius of the map: nearer to their edges nothing is judged
    inline constexpr float kInnerShare = 0.9f;
    inline constexpr int kFaceSamples = 7;
    inline constexpr float kFaceInset = 0.8f;  // of the half size of a face, so that no sample sits on an edge
    inline const Color kFloorTint{200, 220, 180, 255};
    inline const Color kCubeTint{240, 150, 110, 255};

    /// Whether the ray from @p origin along @p direction meets the box of half size @p half around @p center
    inline bool RayMeetsBox(const Vec3& origin, const Vec3& direction, const Vec3& center, float half) {
        const Array<float, 3> from{origin.x - center.x, origin.y - center.y, origin.z - center.z};
        const Array<float, 3> along{direction.x, direction.y, direction.z};
        float enter = 0.0f;
        float leave = std::numeric_limits<float>::max();
        for (size_t axis = 0; axis < from.size(); ++axis) {
            if (along[axis] == 0.0f) {
                if (std::abs(from[axis]) > half) {
                    return false;
                }
                continue;
            }
            const float low = (-half - from[axis]) / along[axis];
            const float high = (half - from[axis]) / along[axis];
            enter = std::max(enter, std::min(low, high));
            leave = std::min(leave, std::max(low, high));
        }
        return enter <= leave;
    }

    /// The colour of the default material of @p tint at @p point, with the normal @p normal, that the directional light reaches, or does not,
    /// seen by the camera of @p scene
    inline Color Surface(const Scene3D& scene, const Vec3& normal, const Color& tint, bool reached, const Vec3& point) {
        const Vec3 toLight = -scene.light.direction.Normalized();
        const Vec3 toViewer = (scene.camera.position - point).Normalized();
        const float lambert = reached ? LambertTerm(normal, toLight) : 0.0f;
        const float sunSpecular = reached ? GpuLook::LightSpecular(normal, toViewer, toLight) : 0.0f;
        const float ambientSpecular = GpuLook::AmbientSpecular(normal, toViewer);
        const Vec4 surface = ColorToLinear(tint);
        const Vec4 light = ColorToLinear(scene.light.color) * scene.light.intensity;
        const Vec4 ambient = ColorToLinear(scene.ambient.color) * scene.ambient.intensity;
        const auto channel = [&](float albedo, float sun, float around) { return LinearToSrgb(albedo * (around + sun * lambert) + around * ambientSpecular + sun * sunSpecular); };
        return {channel(surface.x, light.x, ambient.x), channel(surface.y, light.y, ambient.y), channel(surface.z, light.z, ambient.z), 255};
    }

    /// How many floor pixels of each kind a picture was judged by
    struct JudgedPixels {
        size_t inShadow = 0;
        size_t outside = 0;
    };

    /// A cube that floats above a floor, the top of which is the plane y = 0, seen from above; Renderer3D alone draws it
    struct FloorScene {
        explicit FloorScene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
            }
            EXPECT_TRUE(cube);
            scene.camera.position = Vec3{-2.5f, 6.0f, 5.0f};
            scene.camera.target = Vec3{0.5f, 0.3f, 0.0f};
            scene.camera.fovYRadians = 0.8f;
            scene.light.shadow = DirectionalShadow{.center = kCovered, .radius = kCoveredRadius, .resolution = kSceneMapSize};
            const Mat4 floor = Mat4::Translation(Vec3{0.0f, -0.5f * kFloorThickness, 0.0f}) * Mat4::Scale(Vec3{2.0f * kFloorHalf, kFloorThickness, 2.0f * kFloorHalf});
            scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, kFloorTint}, floor});
            scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, kCubeTint}, Mat4::Translation(kCubeCenter)});
        }

        PixelBuffer Capture(IRenderer& backend) {
            return CaptureFrame(backend, kBackground, [&] {
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
        }

        /// What the floor shows at @p point, in the light or out of it
        [[nodiscard]] Color FloorAt(const Vec3& point, bool reached) const {
            return Surface(scene, Vec3{0.0f, 1.0f, 0.0f}, kFloorTint, reached, point);
        }

        /// Where the light that passes through @p point meets the floor
        [[nodiscard]] Vec3 OnFloor(const Vec3& point) const {
            const Vec3 direction = scene.light.direction;
            return point + direction * (point.y / -direction.y);
        }

        void ExpectAt(const PixelBuffer& image, const Vec3& point, const Color& color) const {
            const Vec3 ndc = Renderer3D::ViewProjection(scene.camera, static_cast<float>(kSceneWidth) / static_cast<float>(kSceneHeight)).TransformPoint(point);
            const Vec2 uv = ShadowMapUv(ndc);  // the same mapping of clip space onto an image, rows from the top
            ExpectPixel(image, static_cast<uint32_t>(uv.x * static_cast<float>(kSceneWidth)), static_cast<uint32_t>(uv.y * static_cast<float>(kSceneHeight)), color);
        }

        /// Judges every pixel that shows the top of the floor clear of the outline of the predicted shadow: ambient alone inside it (with
        /// @p shadowed), the full light outside.
        [[nodiscard]] JudgedPixels ExpectFloor(const PixelBuffer& image, bool shadowed) const {
            const Optional<Mat4> toWorld = Renderer3D::ViewProjection(scene.camera, static_cast<float>(kSceneWidth) / static_cast<float>(kSceneHeight)).Inverse();
            if (!toWorld || image.width != kSceneWidth || image.height != kSceneHeight) {
                ADD_FAILURE() << "no picture of the scene to judge";
                return {};
            }
            const Vec3 toLight = -scene.light.direction.Normalized();
            JudgedPixels judged;
            size_t wrong = 0;
            for (uint32_t y = 0; y < kSceneHeight; ++y) {
                for (uint32_t x = 0; x < kSceneWidth; ++x) {
                    const float ndcX = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSceneWidth) * 2.0f - 1.0f;
                    const float ndcY = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(kSceneHeight) * 2.0f;
                    const Vec3 near = toWorld->TransformPoint(Vec3{ndcX, ndcY, 0.0f});
                    const Vec3 ray = toWorld->TransformPoint(Vec3{ndcX, ndcY, 1.0f}) - near;
                    if (ray.y >= 0.0f) {
                        continue;
                    }
                    const Vec3 point = near + ray * (near.y / -ray.y);
                    if (std::abs(point.x) > kFloorHalf * kInnerShare || std::abs(point.z) > kFloorHalf * kInnerShare || (point - kCovered).Length() > kCoveredRadius * kInnerShare ||
                        RayMeetsBox(near, ray, kCubeCenter, kCubeHalf + kOutlineMargin)) {
                        continue;
                    }
                    const bool surelyDark = RayMeetsBox(point, toLight, kCubeCenter, kCubeHalf - kOutlineMargin);
                    if (!surelyDark && RayMeetsBox(point, toLight, kCubeCenter, kCubeHalf + kOutlineMargin)) {
                        continue;
                    }
                    ++(surelyDark ? judged.inShadow : judged.outside);
                    const Color wanted = Surface(scene, Vec3{0.0f, 1.0f, 0.0f}, kFloorTint, !(surelyDark && shadowed), point);
                    const size_t offset = (static_cast<size_t>(y) * kSceneWidth + x) * kPixelChannels;
                    const bool matches = std::abs(image.rgba[offset] - wanted.r) <= kPixelTolerance && std::abs(image.rgba[offset + 1] - wanted.g) <= kPixelTolerance &&
                                         std::abs(image.rgba[offset + 2] - wanted.b) <= kPixelTolerance;
                    if (!matches && wrong++ == 0) {
                        ADD_FAILURE() << "the first wrong floor pixel is (" << x << ", " << y << "), at x " << point.x << " z " << point.z << (surelyDark ? " inside" : " outside")
                                      << " the predicted shadow";
                        ExpectPixel(image, x, y, wanted);
                    }
                }
            }
            EXPECT_EQ(wrong, 0u) << "wrong floor pixels";
            return judged;
        }

        /// A grid of points over every face of the cube that the light reaches and the camera sees: each shows what the default material gives
        void ExpectLitFaces(const PixelBuffer& image, size_t faces) const {
            size_t found = 0;
            for (const Vec3& normal : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}}) {
                const Vec3 faceCenter = kCubeCenter + normal * kCubeHalf;
                if (LambertTerm(normal, -scene.light.direction.Normalized()) <= 0.0f || Dot(normal, scene.camera.position - faceCenter) <= 0.0f) {
                    continue;
                }
                ++found;
                const Vec3 across = std::abs(normal.x) > 0.0f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
                const Vec3 down = Cross(normal, across);
                for (int row = 0; row < kFaceSamples; ++row) {
                    for (int column = 0; column < kFaceSamples; ++column) {
                        const auto place = [](int index) { return (static_cast<float>(index) / static_cast<float>(kFaceSamples - 1) * 2.0f - 1.0f) * kCubeHalf * kFaceInset; };
                        SCOPED_TRACE(::testing::Message() << "face " << normal.x << " " << normal.y << " " << normal.z << ", sample " << column << " " << row);
                        const Vec3 point = faceCenter + across * place(column) + down * place(row);
                        ExpectAt(image, point, Surface(scene, normal, kCubeTint, true, point));
                    }
                }
            }
            EXPECT_EQ(found, faces);
        }

        Scene3D scene;
        IntrusivePtr<Mesh> cube;
        Renderer3D renderer3D;
    };

    inline void ExpectTheMapOfADepthOnlyPassToDarkenWhatItCovers(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const DepthPainter depthPainter(*device);
        Receiver receiver(backend, *device);
        const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
        const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            depthPainter.Paint(*map, *occluder);
            receiver.Paint(*map);
        });
        ExpectTopLeftShadow(image);
        // The two pixels at the right edge of the occluder: of the 3 x 3 texels around each, one and two columns are open
        ExpectPixel(image, 31, 24, Shade(1.0f / 3.0f));
        ExpectPixel(image, 32, 24, Shade(2.0f / 3.0f));

        // Beyond the far side of the light's volume nothing is in shadow, whatever the map holds
        receiver.constants.lightViewProjection = Mat4::Translation(Vec3{0.0f, 0.0f, 0.6f}) * receiver.constants.lightViewProjection;
        const PixelBuffer beyond = CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); });
        ExpectPixel(beyond, 24, 24, Shade(kLit));
        ExpectPixel(beyond, 40, 40, Shade(kLit));
    }

    inline void ExpectAShadowEdgeToSoftenByThePartOfATexelItCrosses(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const DepthPainter depthPainter(*device);
        Receiver receiver(backend, *device);
        const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
        const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);
        // Every pixel of the Receiver looks up the centre of a texel: moving its light's matrix moves the point off it by a part of a texel
        constexpr float kTexel = 2.0f / static_cast<float>(kMapSize);  // in the clip space of the light
        const Mat4 onTexels = receiver.constants.lightViewProjection;
        const auto moved = [&](float right, float down) {
            receiver.constants.lightViewProjection = Mat4::Translation(Vec3{right * kTexel, -down * kTexel, 0.0f}) * onTexels;
            return CaptureFrame(backend, kBackground, [&] {
                depthPainter.Paint(*map, *occluder);
                receiver.Paint(*map);
            });
        };

        // The last pixel of the occluder along x, where one of the three columns of the filter is open at the centre
        for (const float part : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            SCOPED_TRACE(::testing::Message() << "moved by " << part << " of a texel");
            ExpectPixel(moved(part, 0.0f), 31, 24, Shade((1.0f + part) / 3.0f));
        }
        // Its corner, moved along both axes: of the nine texels of the filter the occluder keeps a part of the columns times a part of the rows
        const float columns = (3.0f - 1.25f) / 3.0f;
        const float rows = (3.0f - 1.5f) / 3.0f;
        ExpectPixel(moved(0.25f, 0.5f), 31, 31, Shade(1.0f - columns * rows));
    }

    inline void ExpectTheBiasToGrowWithTheSlant(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const DepthPainter depthPainter(*device);
        Receiver receiver(backend, *device);
        const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
        // Nearer to the light than the receiver by one and a half biases, over the whole map
        const IntrusivePtr<Mesh> justAbove = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, kReceiverDepth - 1.5f * kBias));
        constexpr float kGrazing = 0.4f;

        const PixelBuffer facing = CaptureFrame(backend, kBackground, [&] {
            depthPainter.Paint(*map, *justAbove);
            receiver.Paint(*map);
        });
        ExpectPixel(facing, kSize / 2, kSize / 2, Shade(kShadowed));

        receiver.SetLambert(kGrazing);
        const PixelBuffer slanted = CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); });
        ExpectPixel(slanted, kSize / 2, kSize / 2, Shade(kLit, kGrazing));
    }

    /// @p framesInFlight is that of the backend
    inline void ExpectADepthTextureOfAColorPassToBeSampledAndLoadedAgain(IRenderer& backend, int framesInFlight) {
        const int frames = 2 * framesInFlight + 1;
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const DepthPainter depthPainter(*device);
        Receiver receiver(backend, *device);
        // The size of the output, so a colour pass takes it
        const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kSize, kSize);
        const IntrusivePtr<Mesh> topLeft = TopLeftOccluder(*device);
        const IntrusivePtr<Mesh> bottomRight = Mesh::Create(*device, QuadData(0.0f, -1.0f, 1.0f, 0.0f, kOccluderDepth));
        std::expected<IntrusivePtr<IGpuPipeline>, String> lit = device->CreatePipeline(GpuSingleDraw::MakeSingleLitPipelineDesc());
        ASSERT_TRUE(lit.has_value()) << lit.error().c_str();
        const FrameConstants frame{Mat4::Identity(), Vec4(0.0f, 0.0f, 1.0f, 0.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};
        const GpuSingleDraw::SingleDrawConstants draw{Mat4::Identity(), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};

        for (int round = 0; round < frames; ++round) {
            SCOPED_TRACE(::testing::Message() << "frame " << round);
            const PixelBuffer first = CaptureFrame(backend, kBackground, [&] {
                PassDesc colored;
                colored.depth = PassDepth{map.Get(), PassLoadOp::Clear, 1.0f};
                device->BeginPass(colored);
                device->SetPipeline(**lit);
                device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
                device->SetConstants(ConstantsSlot::Draw, BytesOf(draw));
                device->SetTexture(0, *receiver.white);
                device->SetVertexBuffer(topLeft->GetVertexBuffer());
                device->SetIndexBuffer(topLeft->GetIndexBuffer(), Mesh::GetIndexType());
                device->DrawIndexed(topLeft->IndexCount(), 0, 0);
                device->EndPass();
                receiver.Paint(*map);
            });
            ExpectTopLeftShadow(first);
            // What the frame before sampled is loaded, added to and sampled again
            const PixelBuffer second = CaptureFrame(backend, kBackground, [&] {
                depthPainter.Paint(*map, *bottomRight, PassLoadOp::Load);
                receiver.Paint(*map);
            });
            ExpectPixel(second, 24, 24, Shade(kShadowed));
            ExpectPixel(second, 40, 40, Shade(kShadowed));
            ExpectPixel(second, 40, 24, Shade(kLit));
        }
    }

    /// @p framesInFlight is that of the backend
    inline void ExpectAMapToBeSampledOverManyFramesAndReplaced(IRenderer& backend, int framesInFlight) {
        const int frames = 2 * framesInFlight + 1;
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const DepthPainter depthPainter(*device);
        Receiver receiver(backend, *device);
        IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
        const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);

        // Written once, then only sampled. Nothing waits for the GPU between these
        for (int frame = 0; frame < frames; ++frame) {
            backend.BeginFrame(kBackground);
            if (frame == 0) {
                depthPainter.Paint(*map, *occluder);
            }
            receiver.Paint(*map);
            backend.Present();
        }
        ExpectPixel(CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); }), 24, 24, Shade(kShadowed));

        for (int frame = 0; frame < frames; ++frame) {
            backend.BeginFrame(kBackground);
            map = device->CreateDepthTexture(frame % 2 == 0 ? kSize : kMapSize, frame % 2 == 0 ? kSize : kMapSize);
            depthPainter.Paint(*map, *occluder);
            receiver.Paint(*map);
            backend.Present();
        }
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); });
        ExpectPixel(image, 24, 24, Shade(kShadowed));
        ExpectPixel(image, 40, 40, Shade(kLit));
    }

    inline void ExpectAMapNothingWroteOrAnAttachmentNotToBeSampled(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const DepthPainter depthPainter(*device);
        Receiver receiver(backend, *device);
        const IntrusivePtr<IGpuDepthTexture> unwritten = device->CreateDepthTexture(kMapSize, kMapSize);
        const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
        const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);

        // The draws are dropped: they have no texture in the slot of the map
        const PixelBuffer dropped = CaptureFrame(backend, kBackground, [&] {
            receiver.Paint(*unwritten);
            receiver.Paint(*receiver.screenDepth);
        });
        ExpectPixel(dropped, 24, 24, kBackground);
        ExpectPixel(dropped, 40, 40, kBackground);

        ExpectTopLeftShadow(CaptureFrame(backend, kBackground, [&] {
            depthPainter.Paint(*map, *occluder);
            receiver.Paint(*map);
        }));
    }

    inline void ExpectRendererThreeDToCastTheShadowOfACube(IRenderer& backend) {
        FloorScene floor(backend);
        // Slanted so that the shadow falls clear of the cube, and one face the camera sees is only grazed
        floor.scene.light.direction = Vec3{1.2f, -1.0f, -0.4f};
        backend.TakeRenderCounters();
        const PixelBuffer image = floor.Capture(backend);
        const RenderCounters counters = backend.TakeRenderCounters();
        EXPECT_EQ(counters.drawCalls, 2u) << "the floor and the cube are one draw, into the map and into the picture";
        EXPECT_EQ(counters.primitives, 4u) << "the instances of the map count too";

        const Vec3 middle = floor.OnFloor(kCubeCenter);
        floor.ExpectAt(image, middle, floor.FloorAt(middle, false));
        // Beside the shadow on each side: a mirrored or shifted map darkens one of these
        for (const Vec3& beside : {Vec3{-middle.x, 0.0f, middle.z}, Vec3{middle.x, 0.0f, 1.5f}, Vec3{2.8f, 0.0f, -2.5f}, Vec3{3.6f, 0.0f, middle.z}}) {
            floor.ExpectAt(image, beside, floor.FloorAt(beside, true));
        }
        const JudgedPixels judged = floor.ExpectFloor(image, true);
        EXPECT_GT(judged.inShadow, 200u);
        EXPECT_GT(judged.outside, 5000u);
        floor.ExpectLitFaces(image, 3);

        floor.scene.light.shadow.reset();
        const PixelBuffer plain = floor.Capture(backend);
        floor.ExpectAt(plain, middle, floor.FloorAt(middle, true));
        EXPECT_EQ(floor.ExpectFloor(plain, false).inShadow, judged.inShadow) << "the same pixels, now in the full light";
    }

    inline void ExpectRendererThreeDToCastAShadowStraightDown(IRenderer& backend) {
        FloorScene floor(backend);
        floor.scene.light.direction = Vec3{0.0f, -1.0f, 0.0f};
        const PixelBuffer image = floor.Capture(backend);
        const Vec3 under = floor.OnFloor(kCubeCenter);
        floor.ExpectAt(image, under, floor.FloorAt(under, false));
        const JudgedPixels judged = floor.ExpectFloor(image, true);
        EXPECT_GT(judged.inShadow, 100u);
        EXPECT_GT(judged.outside, 5000u);
        floor.ExpectLitFaces(image, 1);
    }

    /// The cascade, and so the tile of the atlas, that the picture reads at @p point: the nearest that holds it with the filter's reach to
    /// spare; none: the point is past them all. A case asks it to know that it judges the tile it means to
    inline Optional<uint32_t> CascadeOf(const Scene3D& scene, const Vec3& point) {
        const DirectionalShadow& shadow = *scene.light.shadow;
        const float aspect = static_cast<float>(kSceneWidth) / static_cast<float>(kSceneHeight);
        const ShadowCascades fitted = FitShadowCascades(scene.camera, aspect, scene.light.direction, shadow, {});
        const Vec3 base = fitted.base.TransformPoint(point);
        const float margin = kShadowFilterReachTexels / static_cast<float>(shadow.resolution);
        for (uint32_t i = 0; i < fitted.count; ++i) {
            const Vec4& sampling = fitted.sampling[i];
            const Vec2 uv = ShadowMapUv(Vec3{base.x * sampling.x + sampling.y, base.y * sampling.x + sampling.z, 0.0f});
            if (std::min(uv.x, uv.y) >= margin && std::max(uv.x, uv.y) <= 1.0f - margin && base.z <= 1.0f) {
                return i;
            }
        }
        return {};
    }

    inline void ExpectCascadesToShadowTheFloorAsOneMapDoes(IRenderer& backend) {
        struct Setting {
            uint32_t cascades;
            float distance;
            uint32_t tile;  // the one that holds the middle of the shadow
        };
        // One, two and four tiles, and the shadow in each tile of the largest atlas
        constexpr Array<Setting, 7> kSettings{{{1, 16.0f, 0}, {2, 16.0f, 0}, {2, 9.0f, 1}, {4, 30.0f, 0}, {4, 16.0f, 1}, {4, 10.0f, 2}, {4, 6.0f, 3}}};

        FloorScene floor(backend);
        floor.scene.light.direction = Vec3{1.2f, -1.0f, -0.4f};
        const Vec3 middle = floor.OnFloor(kCubeCenter);
        for (const Setting& setting : kSettings) {
            SCOPED_TRACE(::testing::Message() << setting.cascades << " cascades up to " << setting.distance);
            floor.scene.light.shadow->cascades = setting.cascades;
            floor.scene.light.shadow->distance = setting.distance;
            EXPECT_EQ(CascadeOf(floor.scene, middle).value_or(kMaxShadowCascades), setting.tile);

            const PixelBuffer image = floor.Capture(backend);
            floor.ExpectAt(image, middle, floor.FloorAt(middle, false));
            const JudgedPixels judged = floor.ExpectFloor(image, true);
            EXPECT_GT(judged.inShadow, 200u);
            EXPECT_GT(judged.outside, 5000u);
            floor.ExpectLitFaces(image, 3);
        }
    }

    inline void ExpectAFarCascadeToShadowUpToTheDistanceAndNoFurther(IRenderer& backend) {
        constexpr Vec3 kFarCube{0.0f, 2.0f, -30.0f};
        constexpr float kFarCubeSide = 2.0f;
        FloorScene floor(backend);
        floor.scene.camera.position = Vec3{0.0f, 12.0f, 0.0f};
        floor.scene.camera.target = Vec3{0.0f, 0.0f, -24.0f};
        floor.scene.light.direction = Vec3{0.5f, -1.0f, 0.0f};
        floor.scene.instances[0].model = Mat4::Translation(Vec3{0.0f, -0.5f * kFloorThickness, -30.0f}) * Mat4::Scale(Vec3{40.0f, kFloorThickness, 60.0f});
        floor.scene.instances[1].model = Mat4::Translation(kFarCube) * Mat4::Scale(Vec3{kFarCubeSide, kFarCubeSide, kFarCubeSide});
        floor.scene.light.shadow->cascades = kMaxShadowCascades;
        floor.scene.light.shadow->distance = 36.0f;
        const Vec3 middle = floor.OnFloor(kFarCube);
        EXPECT_EQ(CascadeOf(floor.scene, middle).value_or(kMaxShadowCascades), kMaxShadowCascades - 1);

        const PixelBuffer image = floor.Capture(backend);
        floor.ExpectAt(image, middle, floor.FloorAt(middle, false));
        // Not behind the cube, which hides that part of the floor
        for (const Vec3& aside : {Vec3{-4.0f, 0.0f, 0.0f}, Vec3{4.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 4.0f}}) {
            floor.ExpectAt(image, middle + aside, floor.FloorAt(middle + aside, true));
        }

        floor.scene.light.shadow->distance = 8.0f;
        EXPECT_FALSE(CascadeOf(floor.scene, middle).has_value());
        floor.ExpectAt(floor.Capture(backend), middle, floor.FloorAt(middle, true));
    }

    inline void ExpectACasterHighAboveTheViewToCastIntoItsCascade(IRenderer& backend) {
        FloorScene floor(backend);
        floor.scene.light.direction = Vec3{0.0f, -1.0f, 0.0f};
        // Far past the sphere of any cascade, toward the light, and out of the picture
        constexpr Vec3 kHigh{0.0f, 60.0f, 0.0f};
        floor.scene.instances[1].model = Mat4::Translation(kHigh);
        floor.scene.light.shadow->cascades = kMaxShadowCascades;
        floor.scene.light.shadow->distance = 16.0f;

        const PixelBuffer image = floor.Capture(backend);
        const Vec3 under = floor.OnFloor(kHigh);
        floor.ExpectAt(image, under, floor.FloorAt(under, false));
        const Vec3 aside = under + Vec3{2.0f * kCubeHalf + kOutlineMargin, 0.0f, 0.0f};
        floor.ExpectAt(image, aside, floor.FloorAt(aside, true));
    }

}  // namespace BECore::Tests::GpuShadow
