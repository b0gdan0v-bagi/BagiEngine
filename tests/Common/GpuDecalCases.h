#pragma once

// The decals of Renderer3D on pixels. The tests of the GPU backends call these cases, so they expect the same pixels of each; every case takes a
// started backend with a back buffer of kWidth x kHeight. A camera looks down at 45 degrees on floors and plates about the origin. A picture with
// a decal is judged against one without it, or against one whose surfaces wear the decal's material themselves, so no case works out a colour of
// the lit model. Spots are named as world points, row 0 of a picture being the far side of the floor.

#include <BECore/Math/Angles.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/GpuEnvironmentCases.h>
#include <Common/GpuLdrCases.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuDecal {

    using GpuHdr::DrawsIntoFloatTargets;
    using GpuLdr::ColorAt;
    using GpuLdr::Differences;
    using GpuLdr::Distance;
    using GpuLdr::ExpectSamePicture;
    using GpuLdr::Rgb;
    using GpuLdr::Spot;

    inline constexpr uint32_t kWidth = 160;
    inline constexpr uint32_t kHeight = 120;
    inline constexpr uint32_t kTextureSide = 16;

    inline const Color kBackground{40, 90, 200, 255};
    inline const Color kWhite{255, 255, 255, 255};
    inline const Color kGrey{190, 190, 190, 255};
    inline const Color kRed{255, 40, 40, 255};
    inline const Color kBlue{40, 40, 255, 255};
    inline constexpr float kFloorSide = 8.0f;

    /// A texture of kTextureSide x kTextureSide texels, row 0 first, each what @p texel says
    inline IntrusivePtr<ITexture> MakePicture(IRenderer& backend, FunctionRef<Color(uint32_t x, uint32_t y)> texel, bool data = false) {
        Vector<uint8_t> pixels;
        pixels.reserve(kTextureSide * kTextureSide * kPixelChannels);
        for (uint32_t y = 0; y < kTextureSide; ++y) {
            for (uint32_t x = 0; x < kTextureSide; ++x) {
                const Color color = texel(x, y);
                pixels.insert(pixels.end(), {color.r, color.g, color.b, color.a});
            }
        }
        IntrusivePtr<ITexture> texture = data ? backend.CreateDataTexture(pixels.data(), kTextureSide, kTextureSide) : backend.CreateTexture(pixels.data(), kTextureSide, kTextureSide);
        EXPECT_TRUE(texture);
        return texture;
    }

    /// Red and green above, blue and yellow below, so that no turn and no mirror of it is the picture itself
    inline IntrusivePtr<ITexture> MakeQuadrants(IRenderer& backend) {
        return MakePicture(backend, [](uint32_t x, uint32_t y) {
            const bool right = x >= kTextureSide / 2;
            if (y < kTextureSide / 2) {
                return right ? Color{40, 200, 40, 255} : Color{200, 40, 40, 255};
            }
            return right ? Color{200, 200, 40, 255} : Color{40, 40, 200, 255};
        });
    }

    /// A normal map that leans every texel to growing u and to falling v
    inline IntrusivePtr<ITexture> MakeLeaningMap(IRenderer& backend) {
        return MakePicture(backend, [](uint32_t, uint32_t) { return Color{200, 180, 220, 255}; }, true);
    }

    /// The quadrants, leaning, part metal and glossy, so that every input of the lit surface shows
    inline Material MakeFullMaterial(IRenderer& backend) {
        Material material{MakeQuadrants(backend), kWhite};
        material.normalMap = MakeLeaningMap(backend);
        material.metallic = 0.3f;
        material.roughness = 0.45f;
        return material;
    }

    inline Material Flat(const Color& color) {
        return Material{{}, color};
    }

    /// Plates of MakePlane() before a camera at 45 degrees, and the decals over them
    struct Scene {
        static constexpr size_t kMaxSets = 2;

        explicit Scene(IRenderer& renderer) : backend(renderer), device(renderer.GetGpuDevice()) {
            if (device != nullptr) {
                plane = Mesh::Create(*device, MakePlane(Vec2{1.0f, 1.0f}), "decalPlane"_intern);
            }
            EXPECT_TRUE(plane);
            scene.camera.position = Vec3{0.0f, 8.0f, 8.0f};
            scene.camera.target = Vec3{0.0f, 0.0f, 0.0f};
            scene.camera.fovYRadians = 45.0f * kDegreesToRadians;
            scene.camera.nearPlane = 1.0f;
            scene.camera.farPlane = 40.0f;
            scene.light.direction = Vec3{-0.6f, -1.0f, -0.2f};
            scene.light.intensity = 1.0f;
            scene.ambient.intensity = 0.3f;
            scene.post.tonemap = Tonemap::Aces;
        }

        static Mat4 Placed(const Vec3& center, const Vec3& size, const Mat4& rotation) {
            return Mat4::Translation(center) * rotation * Mat4::Scale(size);
        }

        /// A plate of @p size along its X and Z about @p center, facing its +Y
        MeshInstance& Add(const Vec3& center, const Vec2& size, const Material& material, bool receives = true, const Mat4& rotation = Mat4::Identity()) {
            MeshInstance instance{plane.Get(), material, Placed(center, {size.x, 1.0f, size.y}, rotation)};
            instance.receiveDecals = receives;
            scene.instances.push_back(instance);
            return scene.instances.back();
        }

        /// The floor of side kFloorSide at height 0
        MeshInstance& AddFloor(const Material& material) {
            return Add(Vec3{}, {kFloorSide, kFloorSide}, material);
        }

        /// The same plate as an instance set of one copy
        void AddSet(const Vec3& center, const Vec2& size, const Material& material, bool receives) {
            const size_t index = scene.instanceSets.size();
            ASSERT_LT(index, kMaxSets);
            const Mat4 model = Placed(center, {size.x, 1.0f, size.y}, Mat4::Identity());
            const InstanceData data = InstanceBatches::MakeData(MeshInstance{plane.Get(), material, model});
            buffers[index] = device->CreateBuffer({BufferUsage::Vertex, sizeof(InstanceData), {}}, BytesOf(data));
            ASSERT_TRUE(buffers[index]);
            const Vec3 half{size.x * 0.5f, 0.01f, size.y * 0.5f};
            groups[index] = InstanceGroup{Aabb{center - half, center + half}, 0, 1};
            InstanceSet set{plane.Get(), material, buffers[index].Get(), {&groups[index], 1}};
            set.receiveDecals = receives;
            scene.instanceSets.push_back(set);
        }

        /// A box of @p size about @p center that lays @p material down its -Y
        Decal& AddDecal(const Vec3& center, const Vec3& size, const Material& material, const Mat4& rotation = Mat4::Identity()) {
            Decal decal;
            decal.model = Placed(center, size, rotation);
            decal.material = material;
            scene.decals.push_back(decal);
            return scene.decals.back();
        }

        /// The picture of the scene as it stands
        PixelBuffer Capture() {
            const LogRecorder log;
            PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {}), 0u);
            return image;
        }

        /// The picture without the decals
        PixelBuffer CaptureBare() {
            Vector<Decal> decals;
            decals.swap(scene.decals);
            PixelBuffer image = Capture();
            decals.swap(scene.decals);
            return image;
        }

        /// The pixel that shows the world point @p point
        [[nodiscard]] Spot At(const Vec3& point) const {
            const Vec4 clip = Renderer3D::ViewProjection(scene.camera, static_cast<float>(kWidth) / static_cast<float>(kHeight)) * Vec4{point, 1.0f};
            const float x = (clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(kWidth);
            const float y = (0.5f - clip.y / clip.w * 0.5f) * static_cast<float>(kHeight);
            return {static_cast<uint32_t>(x), static_cast<uint32_t>(y)};
        }

        IRenderer& backend;
        IGpuDevice* device = nullptr;
        Scene3D scene;
        IntrusivePtr<Mesh> plane;
        Array<IntrusivePtr<IGpuBuffer>, kMaxSets> buffers;
        Array<InstanceGroup, kMaxSets> groups;
        Renderer3D renderer3D;
    };

    /// The pixels of the two pictures that differ by more than @p tolerance levels
    inline size_t CountDifferent(const PixelBuffer& a, const PixelBuffer& b, int tolerance) {
        size_t count = 0;
        for (uint32_t y = 0; y < a.height; ++y) {
            for (uint32_t x = 0; x < a.width; ++x) {
                count += Distance(ColorAt(a, {x, y}), ColorAt(b, {x, y})) > tolerance ? 1 : 0;
            }
        }
        return count;
    }

    inline bool IsRed(const Rgb& color) {
        return color[0] > color[1] + 40 && color[0] > color[2] + 40;
    }

    inline bool IsBlue(const Rgb& color) {
        return color[2] > color[0] + 40 && color[2] > color[1] + 40;
    }

    // Lit like the surface

    /// A floor and a decal of one material, with a plate above that casts a shadow and a low one that occludes, both taking no decal
    inline void ExpectADecalToBeLitAsTheFloor(IRenderer& backend, const char* name, FunctionRef<void(Scene&)> change) {
        SCOPED_TRACE(name);
        Scene scene(backend);
        const Material material = MakeFullMaterial(backend);
        scene.AddFloor(material);
        scene.Add({2.0f, 2.0f, 0.0f}, {2.0f, 2.0f}, Flat(kGrey), false);
        scene.Add({-2.0f, 0.25f, 1.5f}, {1.0f, 1.0f}, Flat(kGrey), false);
        const PixelBuffer plain = scene.CaptureBare();
        change(scene);
        const PixelBuffer bare = scene.CaptureBare();
        // What the case is named after is in the picture
        EXPECT_GT(CountDifferent(bare, plain, 4), 40u) << "the change does not show";

        scene.AddDecal(Vec3{}, {kFloorSide, 1.0f, kFloorSide}, material);
        ExpectSamePicture(scene.Capture(), bare, kPixelTolerance, "a decal of the floor's own material");

        scene.scene.decals.front().material.tint = kRed;
        const PixelBuffer tinted = scene.Capture();
        EXPECT_GT(CountDifferent(tinted, bare, 20), 1000u) << "the decal is not drawn";
    }

    inline void ExpectADecalToBeLitAsTheFloorInSunAndShadow(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        {
            SCOPED_TRACE("sun alone");
            Scene scene(backend);
            const Material material = MakeFullMaterial(backend);
            scene.AddFloor(material);
            const PixelBuffer bare = scene.CaptureBare();
            scene.AddDecal(Vec3{}, {kFloorSide, 1.0f, kFloorSide}, material);
            ExpectSamePicture(scene.Capture(), bare, kPixelTolerance, "a decal of the floor's own material");
        }
        ExpectADecalToBeLitAsTheFloor(backend, "a shadow of one box", [](Scene& scene) { scene.scene.light.shadow = DirectionalShadow{}; });
        ExpectADecalToBeLitAsTheFloor(backend, "a shadow of cascades", [](Scene& scene) {
            DirectionalShadow shadow;
            shadow.cascades = 3;
            shadow.distance = 30.0f;
            scene.scene.light.shadow = shadow;
        });
    }

    inline void ExpectADecalToBeLitAsTheFloorByLightsFogAndSky(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        ExpectADecalToBeLitAsTheFloor(backend, "a point light", [](Scene& scene) {
            LocalLight light;
            light.position = Vec3{-1.0f, 1.0f, -0.5f};
            light.color = Color{255, 210, 160, 255};
            light.intensity = 3.0f;
            light.range = 6.0f;
            scene.scene.localLights.push_back(light);
        });
        ExpectADecalToBeLitAsTheFloor(backend, "fog", [](Scene& scene) { scene.scene.fog = Fog3D{Color{120, 140, 200, 255}, 0.08f}; });
        const GpuEnvironment::Sky sky(backend);
        ExpectADecalToBeLitAsTheFloor(backend, "an environment", [&sky](Scene& scene) { scene.scene.environment = sky.Describe(1.0f); });
    }

    inline void ExpectADecalToBeLitAsTheFloorInEveryPath(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        ExpectADecalToBeLitAsTheFloor(backend, "ambient occlusion", [](Scene& scene) {
            scene.scene.ambient.intensity = 0.8f;
            scene.scene.ambientOcclusion = AmbientOcclusionSettings{1.0f, 1.0f, AmbientOcclusionQuality::High};
        });
        ExpectADecalToBeLitAsTheFloor(backend, "no tonemap", [](Scene& scene) { scene.scene.post.tonemap = Tonemap::None; });
        ExpectADecalToBeLitAsTheFloor(backend, "half the render scale", [](Scene& scene) { scene.scene.renderScale = 0.5f; });
        ExpectADecalToBeLitAsTheFloor(backend, "half the render scale without a tonemap", [](Scene& scene) {
            scene.scene.post.tonemap = Tonemap::None;
            scene.scene.renderScale = 0.5f;
        });
    }

    /// The picture, its normal map included, comes out as on a floor that wears it, however the box is turned and stretched
    inline void ExpectADecalToLieAsAPlaneDoes(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        struct Placing {
            const char* name;
            float yaw;
            Vec2 size;
        };
        const Array<Placing, 4> placings{Placing{"no turn", 0.0f, {6.0f, 6.0f}}, Placing{"a quarter turn", 90.0f, {6.0f, 6.0f}}, Placing{"turned and stretched", 30.0f, {7.0f, 3.0f}},
                                         Placing{"half a turn", 180.0f, {6.0f, 4.0f}}};
        const Material material = MakeFullMaterial(backend);
        for (const Placing& placing : placings) {
            SCOPED_TRACE(placing.name);
            const Mat4 rotation = Mat4::RotationY(placing.yaw * kDegreesToRadians);
            Scene reference(backend);
            reference.Add(Vec3{}, placing.size, material, true, rotation);
            const PixelBuffer wanted = reference.CaptureBare();

            Scene scene(backend);
            scene.Add(Vec3{}, placing.size, Flat(kGrey), true, rotation);
            scene.AddDecal(Vec3{}, {placing.size.x, 1.0f, placing.size.y}, material, rotation);
            const PixelBuffer got = scene.Capture();

            Differences differences;
            const Mat4 model = Scene::Placed(Vec3{}, {placing.size.x, 1.0f, placing.size.y}, rotation);
            for (int row = -23; row <= 23; ++row) {
                for (int column = -23; column <= 23; ++column) {
                    const Spot at = scene.At(model.TransformPoint({static_cast<float>(column) * 0.02f, 0.0f, static_cast<float>(row) * 0.02f}));
                    if (Distance(ColorAt(got, at), ColorAt(wanted, at)) > kPixelTolerance) {
                        differences.Add(at, "differs from the plane");
                    }
                }
            }
            differences.ExpectNone("a decal against a plane of the same material");
            // Row 0 of the picture lies to the box's -Z, column 0 to its -X
            const auto quadrant = [&](float x, float z) { return ColorAt(got, scene.At(model.TransformPoint({x, 0.0f, z}))); };
            EXPECT_TRUE(IsRed(quadrant(-0.25f, -0.25f)));
            EXPECT_GT(quadrant(0.25f, -0.25f)[1], quadrant(0.25f, -0.25f)[0] + 40) << "green";
            EXPECT_TRUE(IsBlue(quadrant(-0.25f, 0.25f)));
        }
    }

    // What is touched

    /// Only the floor's points inside the box change: not the sky, not a plate above the box or below it, not the floor beside it
    inline void ExpectNothingOutsideTheBoxToBeTouched(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddFloor(Flat(kGrey));
        scene.Add({5.2f, -1.5f, 0.0f}, {2.0f, 4.0f}, Flat(kGrey));
        scene.Add({-4.8f, 1.5f, 0.0f}, {1.4f, 3.0f}, Flat(kGrey));
        const PixelBuffer bare = scene.CaptureBare();

        // Far wider than the floor, one unit high: only the height keeps the plates out
        Decal& decal = scene.AddDecal(Vec3{}, {30.0f, 1.0f, 30.0f}, Flat(kRed));
        const PixelBuffer wide = scene.Capture();
        EXPECT_TRUE(IsRed(ColorAt(wide, scene.At(Vec3{}))));
        const auto unchanged = [&](const Spot& at, const char* what) { EXPECT_EQ(Distance(ColorAt(wide, at), ColorAt(bare, at)), 0) << what << " (" << at.x << ", " << at.y << ")"; };
        unchanged(scene.At({5.2f, -1.5f, 0.0f}), "the plate below the box");
        unchanged(scene.At({-4.8f, 1.5f, 0.0f}), "the plate above the box");
        unchanged({1, 1}, "the sky");
        unchanged({kWidth - 2, 1}, "the sky");
        unchanged({kWidth / 2, 1}, "the sky");

        constexpr float kHalf = 1.5f;
        decal.model = Mat4::Scale(Vec3{2.0f * kHalf, 1.0f, 2.0f * kHalf});
        const PixelBuffer small = scene.Capture();
        Differences outside;
        size_t changed = 0;
        for (uint32_t y = 0; y < kHeight; ++y) {
            for (uint32_t x = 0; x < kWidth; ++x) {
                if (Distance(ColorAt(small, {x, y}), ColorAt(bare, {x, y})) == 0) {
                    continue;
                }
                ++changed;
                const Vec2 middle{(static_cast<float>(x) + 0.5f) / static_cast<float>(kWidth) * 2.0f - 1.0f, 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(kHeight) * 2.0f};
                const Ray3 ray = scene.scene.camera.MakeRay(middle, static_cast<float>(kWidth) / static_cast<float>(kHeight));
                const Vec3 point = ray.origin + ray.direction * (-ray.origin.y / ray.direction.y);
                if (std::abs(point.x) > kHalf + 0.05f || std::abs(point.z) > kHalf + 0.05f) {
                    outside.Add({x, y}, "changed");
                }
            }
        }
        outside.ExpectNone("outside the box");
        EXPECT_GT(changed, 800u);
        for (const Vec3 point : {Vec3{1.35f, 0.0f, 0.0f}, Vec3{-1.35f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.35f}, Vec3{0.0f, 0.0f, -1.35f}}) {
            EXPECT_TRUE(IsRed(ColorAt(small, scene.At(point)))) << "inside the box at " << point.x << ", " << point.z;
        }
    }

    // Fades

    /// The linear value of the green channel at @p at, which a red decal over grey takes down
    inline float LinearGreen(const PixelBuffer& image, const Spot& at) {
        return SrgbToLinear(static_cast<uint8_t>(ColorAt(image, at)[1]));
    }

    /// @p faded has the decal at @p share of what @p whole has over @p bare
    inline void ExpectShare(const PixelBuffer& faded, const PixelBuffer& bare, const PixelBuffer& whole, const Spot& at, float share, const char* what) {
        const float from = LinearGreen(bare, at);
        const float to = LinearGreen(whole, at);
        ASSERT_GT(from - to, 0.08f) << what << ": the decal does not reach";
        EXPECT_NEAR((from - LinearGreen(faded, at)) / (from - to), share, 0.08f) << what << " (" << at.x << ", " << at.y << ")";
    }

    /// A plate is taken whole up to 60 degrees from the box's +Y, in part between that and 80 and not at all past it, a wall included
    inline void ExpectATurnedSurfaceToFadeOut(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.scene.post.tonemap = Tonemap::None;
        scene.scene.ambient.intensity = 0.6f;
        const auto plate = [&](float x, float degrees) {
            const Vec3 center{x, 1.0f, 0.0f};
            scene.Add(center, {2.0f, 2.0f}, Flat(kGrey), true, Mat4::RotationX(degrees * kDegreesToRadians));
            return center;
        };
        const Vec3 level = plate(-4.2f, 0.0f);
        const Vec3 steep = plate(-1.4f, 70.0f);
        const Vec3 grazing = plate(1.4f, 85.0f);
        const Vec3 wall = plate(4.2f, 90.0f);
        const PixelBuffer bare = scene.CaptureBare();

        Decal& decal = scene.AddDecal({0.0f, 1.0f, 0.0f}, {14.0f, 4.0f, 6.0f}, Flat(kRed));
        const PixelBuffer faded = scene.Capture();
        decal.angleFadeStart = 100.0f * kDegreesToRadians;
        decal.angleFadeEnd = 100.0f * kDegreesToRadians;
        const PixelBuffer whole = scene.Capture();

        const float steepShare = (std::cos(70.0f * kDegreesToRadians) - std::cos(80.0f * kDegreesToRadians)) / (std::cos(60.0f * kDegreesToRadians) - std::cos(80.0f * kDegreesToRadians));
        ExpectShare(faded, bare, whole, scene.At(level), 1.0f, "a level plate");
        ExpectShare(faded, bare, whole, scene.At(steep), steepShare, "a plate at 70 degrees");
        ExpectShare(faded, bare, whole, scene.At(grazing), 0.0f, "a plate at 85 degrees");
        ExpectShare(faded, bare, whole, scene.At(wall), 0.0f, "a wall");
    }

    /// Over `fadeRange` before `drawDistance` from the camera a decal goes, pixel by pixel
    inline void ExpectTheDistanceToFadeADecal(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.scene.post.tonemap = Tonemap::None;
        scene.AddFloor(Flat(kGrey));
        const PixelBuffer bare = scene.CaptureBare();
        Decal& decal = scene.AddDecal(Vec3{}, {kFloorSide, 1.0f, kFloorSide}, Flat(kRed));
        const PixelBuffer whole = scene.Capture();
        decal.drawDistance = 13.0f;
        decal.fadeRange = 3.0f;
        const PixelBuffer faded = scene.Capture();

        const auto share = [&](const Vec3& point) { return std::clamp((13.0f - (point - scene.scene.camera.position).Length()) / 3.0f, 0.0f, 1.0f); };
        const Vec3 near{0.0f, 0.0f, 3.0f};
        const Vec3 middle{0.0f, 0.0f, 0.0f};
        const Vec3 far{0.0f, 0.0f, -3.0f};
        ASSERT_EQ(share(near), 1.0f);
        ASSERT_EQ(share(far), 0.0f);
        ExpectShare(faded, bare, whole, scene.At(near), share(near), "nearer than the fade");
        ExpectShare(faded, bare, whole, scene.At(middle), share(middle), "in the fade");
        ExpectShare(faded, bare, whole, scene.At(far), share(far), "past the draw distance");
    }

    // Order and the mask

    /// A higher `order` lies on top, whatever the list and the textures say
    inline void ExpectTheOrderToSayWhichDecalIsOnTop(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddFloor(Flat(kGrey));
        const auto plain = [&](const Color& color) { return Material{MakePicture(backend, [color](uint32_t, uint32_t) { return color; }), kWhite}; };
        scene.AddDecal({-0.75f, 0.0f, 0.0f}, {3.0f, 1.0f, 3.0f}, plain(kRed));
        scene.AddDecal({0.75f, 0.0f, 0.0f}, {3.0f, 1.0f, 3.0f}, plain(kBlue));
        const Spot both = scene.At(Vec3{});
        const Spot redAlone = scene.At({-1.6f, 0.0f, 0.0f});
        const Spot blueAlone = scene.At({1.6f, 0.0f, 0.0f});

        for (const bool redOnTop : {false, true}) {
            SCOPED_TRACE(redOnTop ? "red on top" : "blue on top");
            scene.scene.decals[0].order = redOnTop ? 1 : 0;
            scene.scene.decals[1].order = redOnTop ? 0 : 1;
            const PixelBuffer image = scene.Capture();
            EXPECT_TRUE(redOnTop ? IsRed(ColorAt(image, both)) : IsBlue(ColorAt(image, both)));
            EXPECT_TRUE(IsRed(ColorAt(image, redAlone)));
            EXPECT_TRUE(IsBlue(ColorAt(image, blueAlone)));
        }
    }

    /// A plate and a set that take no decal keep their bytes, on the floor and above it, while the floor and a set that takes them are painted;
    /// after the decals they are lit, shadowed and occluded as without them
    inline void ExpectWhatTakesNoneToKeepItsBytes(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const bool occluded : {false, true}) {
            SCOPED_TRACE(occluded ? "with ambient occlusion" : "without ambient occlusion");
            Scene scene(backend);
            scene.scene.light.shadow = DirectionalShadow{};
            if (occluded) {
                scene.scene.ambientOcclusion = AmbientOcclusionSettings{1.0f, 1.0f, AmbientOcclusionQuality::Medium};
            }
            LocalLight light;
            light.position = Vec3{-1.0f, 1.5f, 0.0f};
            light.intensity = 3.0f;
            scene.scene.localLights.push_back(light);
            const Material full = MakeFullMaterial(backend);
            scene.AddFloor(Flat(kGrey));
            const Vec3 lying{-2.0f, 0.02f, 0.0f};
            const Vec3 floating{2.0f, 1.0f, 0.0f};
            const Vec3 refusing{0.0f, 0.3f, -2.0f};
            const Vec3 receiving{0.0f, 0.3f, 2.0f};
            scene.Add(lying, {1.5f, 1.5f}, full, false);
            scene.Add(floating, {1.5f, 1.5f}, full, false);
            ASSERT_NO_FATAL_FAILURE(scene.AddSet(refusing, {1.5f, 1.5f}, Flat(kGrey), false));
            ASSERT_NO_FATAL_FAILURE(scene.AddSet(receiving, {1.5f, 1.5f}, Flat(kGrey), true));
            const PixelBuffer bare = scene.CaptureBare();
            scene.AddDecal(Vec3{}, {kFloorSide, 3.0f, kFloorSide}, Flat(kRed));
            const PixelBuffer got = scene.Capture();

            Differences differences;
            for (const Vec3& center : {lying, floating, refusing}) {
                for (int row = -3; row <= 3; ++row) {
                    for (int column = -3; column <= 3; ++column) {
                        const Spot at = scene.At(center + Vec3{static_cast<float>(column) * 0.2f, 0.0f, static_cast<float>(row) * 0.2f});
                        if (Distance(ColorAt(got, at), ColorAt(bare, at)) != 0) {
                            differences.Add(at, "changed");
                        }
                    }
                }
            }
            differences.ExpectNone("what takes no decal");
            EXPECT_TRUE(IsRed(ColorAt(got, scene.At(Vec3{})))) << "the floor";
            EXPECT_TRUE(IsRed(ColorAt(got, scene.At(receiving)))) << "the set that takes decals";
        }
    }

    /// See-through meshes and billboards are laid over a decaled floor as over a floor of the decal's colour, and keep their bytes where no floor is
    inline void ExpectSeeThroughThingsToTakeNone(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add({-2.0f, 0.0f, 0.0f}, {4.0f, 8.0f}, Flat(kRed));
        const Color glass{255, 255, 255, 128};
        scene.Add({2.0f, 0.5f, 1.5f}, {2.0f, 2.0f}, Flat(glass));
        scene.Add({-2.0f, 0.5f, 1.0f}, {2.0f, 2.0f}, Flat(glass));
        const Array<Billboard, 2> billboards{Billboard{{2.0f, 0.6f, -1.5f}, {1.5f, 1.2f}, 0.0f, Color{40, 255, 40, 160}}, Billboard{{-2.0f, 0.6f, -2.0f}, {1.5f, 1.2f}, 0.0f, Color{40, 255, 40, 160}}};
        scene.scene.billboardGroups.push_back(BillboardGroup{{billboards.data(), billboards.size()}});
        const PixelBuffer wanted = scene.CaptureBare();

        scene.scene.instances.front().material.tint = kGrey;
        const PixelBuffer bare = scene.CaptureBare();
        EXPECT_GT(CountDifferent(bare, wanted, 20), 1000u);
        scene.AddDecal(Vec3{}, {12.0f, 3.0f, 10.0f}, Flat(kRed));
        ExpectSamePicture(scene.Capture(), wanted, kPixelTolerance, "a decal under see-through things");
    }

    // The box

    /// A box that holds the camera and reaches past the far plane paints as a fitted one; a mirrored box lays its picture mirrored
    inline void ExpectABoxAroundTheCameraAndAMirroredOneToDraw(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddFloor(Flat(kGrey));
        Decal& decal = scene.AddDecal(Vec3{}, {kFloorSide + 1.0f, 1.0f, kFloorSide + 1.0f}, Flat(kRed));
        const PixelBuffer fitted = scene.Capture();
        ASSERT_TRUE(IsRed(ColorAt(fitted, scene.At(Vec3{}))));
        decal.model = Mat4::Scale(Vec3{200.0f, 200.0f, 200.0f});
        ExpectSamePicture(scene.Capture(), fitted, 1, "a box around the camera");

        decal.material = Material{MakeQuadrants(backend), kWhite};
        decal.model = Mat4::Scale(Vec3{6.0f, 1.0f, 6.0f});
        const PixelBuffer straight = scene.Capture();
        decal.model = Mat4::Scale(Vec3{-6.0f, 1.0f, 6.0f});
        const PixelBuffer mirrored = scene.Capture();
        for (const float x : {-1.5f, 1.5f}) {
            for (const float z : {-1.5f, 1.5f}) {
                EXPECT_LE(Distance(ColorAt(mirrored, scene.At({x, 0.0f, z})), ColorAt(straight, scene.At({-x, 0.0f, z}))), kPixelTolerance) << x << ", " << z;
            }
        }
        EXPECT_GT(Distance(ColorAt(mirrored, scene.At({-1.5f, 0.0f, -1.5f})), ColorAt(straight, scene.At({-1.5f, 0.0f, -1.5f}))), 40);
    }

    /// Multiply and Add change nothing under a clear texel, darken or brighten under a solid one without light of their own, fade with the fog and
    /// leave the alpha of the picture
    inline void ExpectMultiplyAndAddToKeepTheSurfaceUnderAClearTexel(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const BlendMode blend : {BlendMode::Multiply, BlendMode::Add}) {
            SCOPED_TRACE(blend == BlendMode::Multiply ? "multiply" : "add");
            // Clear to the left and solid to the right; the clear texels would show if the alpha did not count
            const Color clear = blend == BlendMode::Multiply ? Color{0, 0, 0, 0} : Color{255, 255, 255, 0};
            const Color solid = blend == BlendMode::Multiply ? Color{128, 128, 128, 255} : Color{100, 100, 100, 255};
            const Material material{MakePicture(backend, [clear, solid](uint32_t x, uint32_t) { return x < kTextureSide / 2 ? clear : solid; }), kWhite};
            Scene scene(backend);
            scene.scene.post.tonemap = Tonemap::None;
            scene.AddFloor(Flat(kGrey));
            const Spot left = scene.At({-1.5f, 0.0f, 0.0f});
            const Spot right = scene.At({1.5f, 0.0f, 0.0f});
            // What the solid half does to the floor: the share of it that Multiply takes, the light that Add gives
            Array<float, 2> strength{};
            for (const bool foggy : {false, true}) {
                SCOPED_TRACE(foggy ? "in fog" : "without fog");
                scene.scene.fog = foggy ? Fog3D{Color{60, 60, 60, 255}, 0.08f} : Fog3D{};
                scene.scene.decals.clear();
                const PixelBuffer bare = scene.Capture();
                scene.AddDecal(Vec3{}, {6.0f, 1.0f, 6.0f}, material).blend = blend;
                const PixelBuffer got = scene.Capture();
                EXPECT_EQ(Distance(ColorAt(got, left), ColorAt(bare, left)), 0) << "under a clear texel";
                const float before = LinearGreen(bare, right);
                const float change = LinearGreen(got, right) - before;
                strength[foggy ? 1 : 0] = blend == BlendMode::Multiply ? change / before : change;
                EXPECT_EQ(got.rgba[(static_cast<size_t>(right.y) * kWidth + right.x) * kPixelChannels + 3], 255) << "the alpha of the picture";
            }
            if (blend == BlendMode::Multiply) {
                // The share of the light the solid texel lets through, taken off what was there
                EXPECT_NEAR(strength[0], SrgbToLinear(solid.g) - 1.0f, 0.05f);
                EXPECT_GT(strength[1], strength[0] + 0.2f) << "fog fades it toward changing nothing";
                EXPECT_LT(strength[1], -0.05f);
            } else {
                EXPECT_NEAR(strength[0], SrgbToLinear(solid.g), 0.02f);
                EXPECT_LT(strength[1], strength[0] - 0.04f) << "fog fades it toward changing nothing";
                EXPECT_GT(strength[1], 0.02f);
            }
        }
    }

    /// A picture of one texel squares over a floor and a plate above it: no line of blurred texels runs along the plate's silhouette, where the
    /// points of neighbouring pixels lie far apart
    inline void ExpectNoSeamAlongASilhouette(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        // Every level of the mip chain below the first is one even colour, which no pixel of the magnified first level is
        const Material checker{MakePicture(backend, [](uint32_t x, uint32_t y) { return (x + y) % 2 == 0 ? Color{220, 20, 20, 255} : Color{20, 220, 20, 255}; }), kWhite};
        constexpr float kPlateSide = 3.0f;
        const Vec3 plate{0.0f, 1.5f, 0.5f};

        Scene reference(backend);
        reference.AddFloor(checker);
        Material part = checker;
        part.uvRect = Rect{(plate.x - kPlateSide * 0.5f) / kFloorSide + 0.5f, (plate.z - kPlateSide * 0.5f) / kFloorSide + 0.5f, kPlateSide / kFloorSide, kPlateSide / kFloorSide};
        reference.Add(plate, {kPlateSide, kPlateSide}, part);
        const PixelBuffer wanted = reference.CaptureBare();

        Scene scene(backend);
        scene.AddFloor(Flat(kWhite));
        scene.Add(plate, {kPlateSide, kPlateSide}, Flat(kWhite));
        scene.AddDecal({0.0f, 1.0f, 0.0f}, {kFloorSide, 3.0f, kFloorSide}, checker);
        const PixelBuffer got = scene.Capture();

        // A tip of the plate's outline one pixel wide has no neighbour of its own surface along an axis, so the decal may leave it
        constexpr size_t kOutlineTips = 4;
        EXPECT_LE(CountDifferent(got, wanted, 24), kOutlineTips) << "a seam against surfaces that wear the picture";
    }

}  // namespace BECore::Tests::GpuDecal
