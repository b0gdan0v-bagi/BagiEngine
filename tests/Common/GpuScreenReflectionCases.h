#pragma once

// The screen-space reflections of Renderer3D on pixels. The tests of the GPU backends call these cases, so they expect the same pixels of each;
// every case takes a started backend with a back buffer of kWidth x kHeight, but that of the long ray, which takes kWidth x kTallHeight. A camera
// looks down at a floor with things standing on it, lit by the ambient light alone. A white metal mirror shows at the pixel of a point's image under the floor the very colour the picture has at the
// point, and a picture with reflections is judged against the same one without, so no case works out a colour of the lit model. Spots are named
// as world points.

#include <BECore/Math/Angles.h>
#include <BECore/Math/Mat4.h>
#include <Common/GpuDecalCases.h>

namespace BECore::Tests::GpuScreenReflection {

    using GpuDecal::CountDifferent;
    using GpuDecal::Flat;
    using GpuDecal::IsBlue;
    using GpuDecal::IsRed;
    using GpuDecal::kBackground;
    using GpuDecal::kBlue;
    using GpuDecal::kGrey;
    using GpuDecal::kRed;
    using GpuDecal::kWhite;
    using GpuDecal::LinearGreen;
    using GpuDecal::MakePicture;
    using GpuDecal::MakeQuadrants;
    using GpuHdr::DrawsIntoFloatTargets;
    using GpuLdr::ColorAt;
    using GpuLdr::Distance;
    using GpuLdr::ExpectSamePicture;
    using GpuLdr::Spot;

    inline constexpr uint32_t kWidth = GpuDecal::kWidth;
    inline constexpr uint32_t kHeight = GpuDecal::kHeight;
    /// The back buffer's height for the case of the long ray, which alone takes another one
    inline constexpr uint32_t kTallHeight = 720;
    inline constexpr float kFloorSide = 12.0f;
    /// Far wider than what the camera sees of it
    inline constexpr float kWideSide = 30.0f;

    /// A surface of metal that reflects in its base colour alone
    inline Material Metal(float roughness, const Color& tint = kWhite) {
        Material material = Flat(tint);
        material.metallic = 1.0f;
        material.roughness = roughness;
        return material;
    }

    struct Scene {
        explicit Scene(IRenderer& renderer, uint32_t pictureHeight = kHeight) : backend(renderer), device(renderer.GetGpuDevice()), rows(pictureHeight) {
            if (device != nullptr) {
                plane = Mesh::Create(*device, MakePlane(Vec2{1.0f, 1.0f}), "reflectionPlane"_intern);
            }
            EXPECT_TRUE(plane);
            scene.camera.position = Vec3{0.0f, 4.0f, 8.0f};
            scene.camera.target = Vec3{0.0f, 0.0f, 0.0f};
            scene.camera.fovYRadians = 45.0f * kDegreesToRadians;
            scene.camera.nearPlane = 1.0f;
            scene.camera.farPlane = 40.0f;
            scene.light.intensity = 0.0f;
            scene.ambient.intensity = 1.0f;
            scene.post.tonemap = Tonemap::Aces;
            scene.screenReflections.strength = 1.0f;
        }

        MeshInstance& Add(const Material& material, const Mat4& model) {
            scene.instances.push_back(MeshInstance{plane.Get(), material, model});
            return scene.instances.back();
        }

        /// The floor at height 0, u along +X and v along +Z
        MeshInstance& AddFloor(const Material& material, float side = kFloorSide) {
            return Add(material, Mat4::Scale(Vec3{side, 1.0f, side}));
        }

        /// A plate that stands upright about @p center and faces +Z, towards the camera; row 0 of its texture is at its top
        MeshInstance& AddPanel(const Vec3& center, const Vec2& size, const Material& material) {
            return Add(material, Mat4::Translation(center) * Mat4::RotationX(90.0f * kDegreesToRadians) * Mat4::Scale(Vec3{size.x, 1.0f, size.y}));
        }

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

        /// The picture with the reflections off
        PixelBuffer CaptureOff() {
            const float strength = scene.screenReflections.strength;
            scene.screenReflections.strength = 0.0f;
            PixelBuffer image = Capture();
            scene.screenReflections.strength = strength;
            return image;
        }

        /// The pixel that shows the world point @p point, which the camera has to see
        [[nodiscard]] Spot At(const Vec3& point) const {
            const Vec4 clip = Renderer3D::ViewProjection(scene.camera, static_cast<float>(kWidth) / static_cast<float>(rows)) * Vec4{point, 1.0f};
            const float x = (clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(kWidth);
            const float y = (0.5f - clip.y / clip.w * 0.5f) * static_cast<float>(rows);
            EXPECT_TRUE(x >= 0.0f && x < static_cast<float>(kWidth) && y >= 0.0f && y < static_cast<float>(rows)) << "off the picture: " << x << ", " << y;
            return {static_cast<uint32_t>(std::clamp(x, 0.0f, static_cast<float>(kWidth - 1))), static_cast<uint32_t>(std::clamp(y, 0.0f, static_cast<float>(rows - 1)))};
        }

        /// The pixel of the floor where a mirror at height 0 shows the world point @p point
        [[nodiscard]] Spot Mirrored(const Vec3& point) const {
            return At({point.x, -point.y, point.z});
        }

        IRenderer& backend;
        IGpuDevice* device = nullptr;
        uint32_t rows = kHeight;  ///< of the back buffer
        Scene3D scene;
        IntrusivePtr<Mesh> plane;
        Renderer3D renderer3D;
    };

    inline int Change(const PixelBuffer& a, const PixelBuffer& b, const Spot& at) {
        return Distance(ColorAt(a, at), ColorAt(b, at));
    }

    /// The panel of the cases: 3 wide and 2 high, its foot on the floor at z = -1
    inline constexpr float kPanelZ = -1.0f;

    inline void AddStandingPanel(Scene& scene, const Material& material) {
        scene.AddPanel({0.0f, 1.0f, kPanelZ}, {3.0f, 2.0f}, material);
    }

    /// A mirror floor shows the four quadrants of a panel upside down below it, left and right as they are, at the whole and a smaller render scale
    inline void ExpectAMirrorFloorToShowWhatStandsOnItUpsideDown(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const float renderScale : {1.0f, 0.5f}) {
            SCOPED_TRACE(::testing::Message() << "render scale " << renderScale);
            Scene scene(backend);
            scene.scene.renderScale = renderScale;
            scene.AddFloor(Metal(0.0f));
            AddStandingPanel(scene, Material{MakeQuadrants(backend), kWhite});
            const PixelBuffer off = scene.CaptureOff();
            const PixelBuffer on = scene.Capture();
            for (const float x : {-0.75f, 0.75f}) {
                for (const float y : {0.5f, 1.5f}) {
                    SCOPED_TRACE(::testing::Message() << "the point " << x << ", " << y);
                    const Vec3 point{x, y, kPanelZ};
                    const int tolerance = renderScale < 1.0f ? 8 : 5;
                    EXPECT_LE(Distance(ColorAt(on, scene.Mirrored(point)), ColorAt(on, scene.At(point))), tolerance);
                    EXPECT_GT(Change(on, off, scene.Mirrored(point)), 40);
                }
            }
            // The quadrants are told apart, so the comparisons above say which of them is where
            EXPECT_TRUE(IsBlue(ColorAt(on, scene.Mirrored({-0.75f, 0.5f, kPanelZ}))));
            EXPECT_TRUE(IsRed(ColorAt(on, scene.Mirrored({-0.75f, 1.5f, kPanelZ}))));
        }
    }

    inline void ExpectAMetalFloorToTintTheReflection(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddFloor(Metal(0.0f, Color{255, 128, 40, 255}));
        AddStandingPanel(scene, Flat(Color{120, 120, 120, 255}));
        const PixelBuffer off = scene.CaptureOff();
        const PixelBuffer on = scene.Capture();
        const Vec3 point{0.0f, 1.0f, kPanelZ};
        const GpuLdr::Rgb reflected = ColorAt(on, scene.Mirrored(point));
        EXPECT_GT(reflected[0], reflected[1] + 15);
        EXPECT_GT(reflected[1], reflected[2] + 15);
        // The grey panel, and no longer the white ambient light
        EXPECT_LT(reflected[0], ColorAt(off, scene.Mirrored(point))[0] - 30);
    }

    inline void ExpectWhatReflectsNothingToKeepItsBytes(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const Material matte{MakePicture(backend, [](uint32_t, uint32_t) { return Color{0, 255, 255, 255}; }, true), kWhite};
        Material mapped = Metal(1.0f);
        mapped.metallicRoughnessMap = matte.texture;
        struct Floor {
            const char* name;
            Material material;
        };
        for (const Floor& floor : {Floor{"fully rough", Flat(kGrey)}, Floor{"above the roughest that reflects", Metal(0.5f)}, Floor{"matte by its map", mapped}}) {
            SCOPED_TRACE(floor.name);
            Scene scene(backend);
            scene.AddFloor(floor.material);
            AddStandingPanel(scene, Flat(kRed));
            const PixelBuffer off = scene.CaptureOff();
            ExpectSamePicture(scene.Capture(), off, 0, floor.name);
        }

        Scene scene(backend);
        scene.AddFloor(Metal(0.0f));
        AddStandingPanel(scene, Flat(kRed));
        const PixelBuffer before = scene.CaptureOff();
        EXPECT_GT(CountDifferent(scene.Capture(), before, 20), 500u);
        ExpectSamePicture(scene.CaptureOff(), before, 0, "off again after reflections were drawn");
    }

    /// Where the screen has no answer the mirror keeps the bytes it had: the sky, a thing above the picture, the floor itself at any angle
    inline void ExpectAMissToKeepTheEnvironment(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const GpuEnvironment::Sky sky(backend);
        const auto expectNoChange = [&](const char* name, FunctionRef<void(Scene&)> change) {
            SCOPED_TRACE(name);
            Scene scene(backend);
            scene.AddFloor(Metal(0.0f));
            change(scene);
            const PixelBuffer off = scene.CaptureOff();
            ExpectSamePicture(scene.Capture(), off, 0, name);
        };
        expectNoChange("the clear colour above", [](Scene&) {});
        expectNoChange("an environment", [&sky](Scene& scene) {
            Environment3D environment = sky.Describe(0.6f);
            environment.showSky = false;
            scene.scene.environment = environment;
        });
        expectNoChange("a sky that is drawn", [&sky](Scene& scene) { scene.scene.environment = sky.Describe(0.6f); });
        expectNoChange("a sky in fog", [&sky](Scene& scene) {
            scene.scene.environment = sky.Describe(0.6f);
            scene.scene.fog = Fog3D{Color{120, 140, 200, 255}, 0.08f};
        });
        expectNoChange("a sun with a shadow", [](Scene& scene) {
            scene.scene.light.intensity = 1.0f;
            scene.scene.light.shadow = DirectionalShadow{};
        });
        expectNoChange("a grazing view", [&sky](Scene& scene) {
            scene.scene.camera.position = Vec3{0.0f, 0.5f, 8.0f};
            scene.scene.camera.target = Vec3{0.0f, 0.3f, 0.0f};
            scene.scene.environment = sky.Describe(0.6f);
        });
        // Its image under the floor is on the picture, the panel itself above it
        expectNoChange("a panel above the picture", [](Scene& scene) { scene.AddPanel({0.0f, 4.3f, kPanelZ}, {3.0f, 1.4f}, Flat(kRed)); });
    }

    /// A hit stands in the place of exactly what the lit shader took of the environment, so the mirror shows the colour of the thing under any
    /// lighting, and the fog thins it as it thins the floor
    inline void ExpectAHitToReplaceTheEnvironment(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const GpuEnvironment::Sky sky(backend);
        const Material quadrants{MakeQuadrants(backend), kWhite};
        const auto expectTheThing = [&](const char* name, FunctionRef<void(Scene&)> change) {
            SCOPED_TRACE(name);
            Scene scene(backend);
            scene.AddFloor(Metal(0.0f));
            AddStandingPanel(scene, quadrants);
            change(scene);
            const PixelBuffer off = scene.CaptureOff();
            const PixelBuffer on = scene.Capture();
            for (const float x : {-0.75f, 0.75f}) {
                const Vec3 point{x, 1.5f, kPanelZ};
                EXPECT_LE(Distance(ColorAt(on, scene.Mirrored(point)), ColorAt(on, scene.At(point))), 5) << "at x " << x;
                EXPECT_GT(Change(on, off, scene.Mirrored(point)), 15) << "at x " << x;
            }
            for (const float x : {-3.0f, 3.0f}) {
                EXPECT_EQ(Change(on, off, scene.At({x, 0.0f, 2.0f})), 0) << "beside the reflection, at x " << x;
            }
        };
        expectTheThing("a coloured ambient light", [](Scene& scene) { scene.scene.ambient.color = Color{150, 190, 255, 255}; });
        expectTheThing("an environment", [&sky](Scene& scene) { scene.scene.environment = sky.Describe(0.6f); });
        expectTheThing("a turned environment", [&sky](Scene& scene) { scene.scene.environment = sky.Describe(0.6f, 90.0f * kDegreesToRadians); });
        expectTheThing("ambient occlusion", [](Scene& scene) { scene.scene.ambientOcclusion = AmbientOcclusionSettings{1.0f, 0.5f, AmbientOcclusionQuality::High}; });

        Scene scene(backend);
        scene.AddFloor(Metal(0.0f));
        AddStandingPanel(scene, Flat(kRed));
        const Spot at = scene.Mirrored({0.0f, 1.0f, kPanelZ});
        const auto changeInFog = [&](float density) {
            scene.scene.fog = Fog3D{Color{120, 140, 200, 255}, density};
            const PixelBuffer off = scene.CaptureOff();
            return Change(scene.Capture(), off, at);
        };
        const int clear = changeInFog(0.0f);
        const int thin = changeInFog(0.1f);
        EXPECT_GT(thin, 20);
        EXPECT_LT(thin, clear - 20);
        EXPECT_LE(changeInFog(3.0f), 1) << "nothing of the floor is seen";
    }

    /// The share of its hit a pixel of @p on shows, between what @p off has there (0) and @p full (1), by the green that a red thing takes
    inline float ReflectedShare(const PixelBuffer& on, const PixelBuffer& off, const Spot& at, float full) {
        const float none = LinearGreen(off, at);
        return (none - LinearGreen(on, at)) / (none - full);
    }

    /// Walks a line of pixels out of the middle of a reflection: all of it at the start, none at the end and no step on the way
    inline void ExpectAShareToFall(const PixelBuffer& on, const PixelBuffer& off, const Spot& start, int stepX, int stepY, int length, const char* what) {
        SCOPED_TRACE(what);
        const float full = LinearGreen(on, start);
        float previous = 1.0f;
        int between = 0;
        for (int i = 0; i <= length; ++i) {
            const Spot at{static_cast<uint32_t>(static_cast<int>(start.x) + stepX * i), static_cast<uint32_t>(static_cast<int>(start.y) + stepY * i)};
            const float share = ReflectedShare(on, off, at, full);
            EXPECT_LE(std::abs(share - previous), 0.3f) << "a step at " << at.x << ", " << at.y;
            between += share > 0.15f && share < 0.85f ? 1 : 0;
            previous = share;
        }
        EXPECT_LT(previous, 0.1f) << "the end of the line";
        EXPECT_GE(between, 3) << "a soft edge";
    }

    inline void ExpectTheReflectionToFadeTowardsTheScreensBorders(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kWallZ = -2.0f;
        {
            Scene scene(backend);
            scene.AddFloor(Metal(0.0f), kWideSide);
            scene.AddPanel({0.0f, 1.0f, kWallZ}, {kWideSide, 2.0f}, Flat(kRed));
            const PixelBuffer off = scene.CaptureOff();
            const PixelBuffer on = scene.Capture();
            const Spot middle = scene.Mirrored({0.0f, 0.75f, kWallZ});
            EXPECT_TRUE(IsRed(ColorAt(on, middle)));
            ExpectAShareToFall(on, off, middle, -1, 0, static_cast<int>(middle.x), "towards the left border");
            ExpectAShareToFall(on, off, middle, 1, 0, static_cast<int>(kWidth - 1 - middle.x), "towards the right border");
        }
        // A wall higher than the picture: the far rows of its image reflect what is near the top of the picture and past it
        Scene scene(backend);
        scene.AddFloor(Metal(0.0f), kWideSide);
        scene.AddPanel({0.0f, 4.0f, kWallZ}, {4.0f, 8.0f}, Flat(kRed));
        const PixelBuffer off = scene.CaptureOff();
        const PixelBuffer on = scene.Capture();
        const Spot near = scene.Mirrored({0.0f, 0.75f, kWallZ});
        const Spot far = scene.Mirrored({0.0f, 5.0f, kWallZ});
        ExpectAShareToFall(on, off, near, 0, 1, static_cast<int>(far.y - near.y), "towards the top border");
    }

    /// The pixels of the row of the image of height @p height that are in between the two panels of the case of the blur
    inline int BlurWidth(const Scene& scene, const PixelBuffer& image, float height) {
        const Spot left = scene.Mirrored({-1.2f, height, kPanelZ});
        const Spot right = scene.Mirrored({1.2f, height, kPanelZ});
        const int dark = ColorAt(image, left)[1];
        const int bright = ColorAt(image, right)[1];
        EXPECT_GT(bright - dark, 100) << "the two panels are told apart at height " << height;
        const int margin = (bright - dark) / 5;
        int width = 0;
        for (uint32_t x = left.x; x <= right.x; ++x) {
            const int value = ColorAt(image, {x, left.y})[1];
            width += value > dark + margin && value < bright - margin ? 1 : 0;
        }
        return width;
    }

    /// The edge between a black and a white panel: sharp in a mirror, and in a rough one sharp at the foot and wider with the height, which is the
    /// length of the ray
    inline void ExpectTheBlurToGrowWithRoughnessAndDistance(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kFoot = 0.2f;
        constexpr float kFar = 2.0f;
        struct Widths {
            int foot = 0;
            int far = 0;
        };
        const auto widths = [&](float roughness) {
            Scene scene(backend);
            scene.scene.screenReflections.maxRoughness = 0.6f;
            scene.AddFloor(Metal(roughness));
            scene.AddPanel({-1.0f, 1.2f, kPanelZ}, {2.0f, 2.4f}, Flat(Color{0, 0, 0, 255}));
            scene.AddPanel({1.0f, 1.2f, kPanelZ}, {2.0f, 2.4f}, Flat(kWhite));
            const PixelBuffer image = scene.Capture();
            return Widths{BlurWidth(scene, image, kFoot), BlurWidth(scene, image, kFar)};
        };
        const Widths mirror = widths(0.0f);
        const Widths glossy = widths(0.18f);
        const Widths rough = widths(0.35f);
        EXPECT_LE(mirror.foot, 1);
        EXPECT_LE(mirror.far, 1);
        EXPECT_LE(rough.foot, 3);
        EXPECT_GE(rough.far, rough.foot + 3);
        EXPECT_GT(rough.far, glossy.far);
        EXPECT_GT(glossy.far, mirror.far);
    }

    /// A wall of one colour is of one colour in a mirror of any roughness: every level of the atlas is read inside its own tile
    inline void ExpectEveryBlurLevelToReadItsOwnTile(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kWallZ = -2.0f;
        for (const float roughness : {0.0f, 0.12f, 0.2f, 0.28f, 0.35f}) {
            SCOPED_TRACE(::testing::Message() << "roughness " << roughness);
            Scene scene(backend);
            scene.scene.screenReflections.maxRoughness = 0.6f;
            scene.AddFloor(Metal(roughness), kWideSide);
            scene.AddPanel({0.0f, 4.0f, kWallZ}, {kWideSide, 8.0f}, Flat(kRed));
            const PixelBuffer off = scene.CaptureOff();
            const PixelBuffer on = scene.Capture();
            const Spot middle = scene.Mirrored({0.0f, 1.8f, kWallZ});
            EXPECT_TRUE(IsRed(ColorAt(on, middle)));
            EXPECT_GT(Change(on, off, middle), 40);
            for (const float x : {-2.5f, -1.0f, 0.0f, 1.0f, 2.5f}) {
                // Far enough above the wall's foot that the widest blur does not reach the floor there
                for (const float height : {1.8f, 2.0f, 2.2f}) {
                    const GpuLdr::Rgb got = ColorAt(on, scene.Mirrored({x, height, kWallZ}));
                    EXPECT_LE(Distance(got, ColorAt(on, middle)), 6) << x << ", " << height << ": " << got[0] << " " << got[1] << " " << got[2] << " against " << ColorAt(on, middle)[0] << " "
                                                                     << ColorAt(on, middle)[1] << " " << ColorAt(on, middle)[2];
                }
            }
        }
    }

    /// A bar five pixels high, high over the floor of a tall picture, where its image takes a ray hundreds of pixels long: a line without a gap,
    /// since no step of the march is longer than the bar
    inline void ExpectALongRayNotToPassOverAThinThing(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const float height : {1.6f, 1.75f, 1.9f, 2.05f, 2.2f, 2.35f}) {
            SCOPED_TRACE(::testing::Message() << "a bar at height " << height);
            Scene scene(backend, kTallHeight);
            scene.AddFloor(Metal(0.0f));
            scene.AddPanel({0.0f, height, kPanelZ}, {3.0f, 0.05f}, Flat(kRed));
            const PixelBuffer on = scene.Capture();
            const Spot middle = scene.Mirrored({0.0f, height, kPanelZ});
            // The middle half: the border fade takes the sides of so narrow a picture
            for (uint32_t x = kWidth / 4; x < kWidth * 3 / 4; ++x) {
                bool red = false;
                for (uint32_t y = middle.y - 4; y <= middle.y + 4; ++y) {
                    red = red || IsRed(ColorAt(on, {x, y}));
                }
                EXPECT_TRUE(red) << "a gap in the column " << x;
            }
        }
    }

    /// The rays of the floor pass far behind a bar that hangs near the camera: nothing of it is smeared onto the floor, unless a surface counts
    /// as thick enough to reach them
    inline void ExpectAThinThingInFrontNotToSmear(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddFloor(Metal(0.0f));
        // On the way from the camera to the middle of the floor; its image under the floor is below the picture
        scene.AddPanel({0.0f, 2.5f, 5.0f}, {2.0f, 0.15f}, Flat(kRed));
        const PixelBuffer off = scene.CaptureOff();
        ASSERT_TRUE(IsRed(ColorAt(off, scene.At({0.0f, 2.5f, 5.0f}))));
        ExpectSamePicture(scene.Capture(), off, 0, "behind a thin thing");
        scene.scene.screenReflections.thickness = 20.0f;
        EXPECT_GT(CountDifferent(scene.Capture(), off, 20), 50u) << "the rays do cross the bar on the screen";
    }

    /// One draw, a mirror on the left half of the floor's roughness map and matte on the right
    inline void ExpectOneBatchToReflectOnlyWhereItsMapIsSmooth(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        Material floor = Metal(1.0f);
        floor.metallicRoughnessMap = MakePicture(backend, [](uint32_t x, uint32_t) { return x < GpuDecal::kTextureSide / 2 ? Color{0, 0, 255, 255} : Color{0, 255, 255, 255}; }, true);
        scene.AddFloor(floor);
        scene.AddPanel({0.0f, 1.0f, kPanelZ}, {6.0f, 2.0f}, Flat(kRed));
        const PixelBuffer off = scene.CaptureOff();
        const PixelBuffer on = scene.Capture();
        for (const float x : {1.0f, 2.0f}) {
            for (const float height : {0.5f, 1.5f}) {
                EXPECT_TRUE(IsRed(ColorAt(on, scene.Mirrored({-x, height, kPanelZ})))) << "the smooth half at " << -x << ", " << height;
                EXPECT_EQ(Change(on, off, scene.Mirrored({x, height, kPanelZ})), 0) << "the matte half at " << x << ", " << height;
            }
        }
    }

    /// A floor whose normals lean towards +X sends its rays that way, so a thing appears in it further towards -X
    inline void ExpectANormalMapToBendTheReflection(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        struct Image {
            float column = 0.0f;
            size_t pixels = 0;
        };
        const auto imageOfAPole = [&](const Material& floor) {
            Scene scene(backend);
            scene.AddFloor(floor);
            scene.AddPanel({0.0f, 1.0f, kPanelZ}, {0.8f, 2.0f}, Flat(kRed));
            const PixelBuffer on = scene.Capture();
            Image image;
            for (uint32_t y = scene.At({0.0f, 0.0f, kPanelZ}).y + 2; y < kHeight; ++y) {
                for (uint32_t x = 0; x < kWidth; ++x) {
                    if (IsRed(ColorAt(on, {x, y}))) {
                        image.column += static_cast<float>(x);
                        ++image.pixels;
                    }
                }
            }
            if (image.pixels > 0) {
                image.column /= static_cast<float>(image.pixels);
            }
            return image;
        };
        const Image flat = imageOfAPole(Metal(0.0f));
        Material leaning = Metal(0.0f);
        leaning.normalMap = MakePicture(backend, [](uint32_t, uint32_t) { return Color{146, 128, 254, 255}; }, true);
        const Image bent = imageOfAPole(leaning);
        ASSERT_GT(flat.pixels, 100u);
        ASSERT_GT(bent.pixels, 100u);
        EXPECT_NEAR(flat.column, static_cast<float>(kWidth) * 0.5f, 1.5f);
        EXPECT_LT(bent.column, flat.column - 4.0f);
    }

    /// Glass and a billboard lie over the reflections: half clear ones let them through, and under opaque ones nothing is added
    inline void ExpectSeeThroughThingsToLieOverTheReflections(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        for (const bool clear : {true, false}) {
            SCOPED_TRACE(clear ? "half clear" : "opaque but for a level");
            Scene scene(backend);
            scene.AddFloor(Metal(0.0f));
            AddStandingPanel(scene, Flat(kRed));
            // Both before the image of the panel: a mesh to the left, a billboard to the right
            const Spot underGlass = scene.Mirrored({-1.0f, 1.25f, kPanelZ});
            const Spot underBillboard = scene.Mirrored({1.0f, 1.25f, kPanelZ});
            const PixelBuffer bare = scene.CaptureOff();
            scene.AddPanel({-1.0f, 0.5f, 2.5f}, {1.5f, 1.0f}, Flat(Color{40, 255, 40, static_cast<uint8_t>(clear ? 128 : 254)}));
            const Array<Billboard, 1> billboards{Billboard{{1.0f, 0.5f, 2.5f}, {1.5f, 1.2f}, 0.0f, Color{255, 255, 40, static_cast<uint8_t>(clear ? 128 : 255)}}};
            scene.scene.billboardGroups.push_back(BillboardGroup{{billboards.data(), billboards.size()}});
            const PixelBuffer off = scene.CaptureOff();
            const PixelBuffer on = scene.Capture();
            for (const Spot& at : {underGlass, underBillboard}) {
                SCOPED_TRACE(::testing::Message() << at.x << ", " << at.y);
                EXPECT_GT(Change(off, bare, at), 30) << "the see-through thing is not there";
                if (clear) {
                    EXPECT_GT(Change(on, off, at), 20) << "the reflection behind it";
                } else {
                    EXPECT_LE(Change(on, off, at), 3) << "the reflection over it";
                }
            }
        }
    }

    /// A decal on a wet floor is part of the lit picture: the reflection is added over it as over the floor, and where no ray hits it is as it was
    inline void ExpectADecalAndReflectionsTogether(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        Material wet = Flat(kGrey);
        wet.roughness = 0.05f;
        scene.AddFloor(wet);
        AddStandingPanel(scene, Flat(kRed));
        const Spot both = scene.Mirrored({-1.0f, 1.0f, kPanelZ});
        const Spot reflection = scene.Mirrored({1.0f, 1.0f, kPanelZ});
        const Spot decalAlone = scene.At({-2.0f, 0.0f, 2.5f});
        const PixelBuffer bare = scene.Capture();

        Decal decal;
        decal.model = Mat4::Translation({-1.75f, 0.0f, 1.5f}) * Mat4::Scale(Vec3{2.5f, 0.5f, 4.0f});
        decal.material = Flat(kBlue);
        scene.scene.decals.push_back(decal);
        const PixelBuffer off = scene.CaptureOff();
        const PixelBuffer on = scene.Capture();
        EXPECT_TRUE(IsBlue(ColorAt(on, decalAlone)));
        EXPECT_EQ(Change(on, off, decalAlone), 0);
        EXPECT_TRUE(IsBlue(ColorAt(off, both)));
        EXPECT_GT(Change(on, off, both), 5) << "the reflection on the decal";
        EXPECT_GT(Change(on, off, reflection), 5) << "the reflection beside the decal";
        EXPECT_EQ(Change(on, bare, reflection), 0);
    }

    /// With the temporal anti-aliasing a moment drawn twice has the same bytes: nothing of the march depends on the time
    inline void ExpectAMomentDrawnTwiceToRepeat(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.scene.post.taa.enabled = true;
        scene.scene.screenReflections.maxRoughness = 0.6f;
        scene.AddFloor(Metal(0.25f));
        AddStandingPanel(scene, Material{MakeQuadrants(backend), kWhite});
        scene.scene.temporal.frame = 1;
        scene.Capture();
        scene.scene.temporal.frame = 2;
        const PixelBuffer first = scene.Capture();
        ExpectSamePicture(scene.Capture(), first, 0, "the same moment again");
        EXPECT_GT(CountDifferent(scene.CaptureOff(), first, 20), 500u);
    }

}  // namespace BECore::Tests::GpuScreenReflection
