#pragma once

// The pictures of point and spot lights under Renderer3D on a GPU backend. The tests of the backends call them, so they expect the same pixels
// of each: every case takes a started backend with a back buffer of GpuLight::kWidth x kHeight.

#include <Common/GpuLook.h>
#include <Common/GpuShadowCases.h>
#include <Common/GpuSkinningCases.h>

namespace BECore::Tests::GpuLight {

    inline constexpr uint32_t kWidth = GpuShadow::kSceneWidth;
    inline constexpr uint32_t kHeight = GpuShadow::kSceneHeight;
    inline constexpr float kAspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);
    inline constexpr float kAmbient = 0.1f;

    /// A pixel and the point of a plane that its middle shows
    struct Sample {
        uint32_t x = 0;
        uint32_t y = 0;
        Vec3 point;
    };

    /// The pixel that shows @p point, on the plane through the origin with the normal @p normal. Its point is that of the pixel's middle, so
    /// an expected colour has no error of rounding to a pixel.
    inline Sample SampleAt(const Camera3D& camera, const Vec3& point, const Vec3& normal) {
        const Vec3 ndc = Renderer3D::ViewProjection(camera, kAspect).TransformPoint(point);
        const auto x = static_cast<uint32_t>((ndc.x * 0.5f + 0.5f) * static_cast<float>(kWidth));
        const auto y = static_cast<uint32_t>((0.5f - ndc.y * 0.5f) * static_cast<float>(kHeight));
        const Vec2 middle{(static_cast<float>(x) + 0.5f) / static_cast<float>(kWidth) * 2.0f - 1.0f, 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(kHeight) * 2.0f};
        const Ray3 ray = camera.MakeRay(middle, kAspect);
        return {x, y, ray.origin + ray.direction * (-Dot(ray.origin, normal) / Dot(ray.direction, normal))};
    }

    /// The share of a spot's light that its cone lets to @p point, worked out from the angles
    inline float ConeShare(const LocalLight& lamp, const Vec3& point) {
        if (!lamp.cone) {
            return 1.0f;
        }
        const float inner = std::cos(lamp.cone->innerAngleRadians * 0.5f);
        const float outer = std::cos(lamp.cone->outerAngleRadians * 0.5f);
        const float cosine = Dot(lamp.cone->direction.Normalized(), (point - lamp.position).Normalized());
        const float share = std::clamp((cosine - outer) / (inner - outer), 0.0f, 1.0f);
        return share * share;
    }

    /// The linear light that @p lamp gives a surface at @p point with the unit normal @p normal
    inline Vec3 Received(const LocalLight& lamp, const Vec3& point, const Vec3& normal) {
        const Vec3 toLamp = lamp.position - point;
        const float falloff = LocalLightFalloff(toLamp.LengthSquared(), 1.0f / (lamp.range * lamp.range));
        const Vec4 color = ColorToLinear(lamp.color);
        return Vec3{color.x, color.y, color.z} * (lamp.intensity * LambertTerm(normal, toLamp.Normalized()) * falloff * ConeShare(lamp, point));
    }

    /// The linear specular light of @p lamp that the default material gives a viewer in the direction @p toViewer at @p point with the unit
    /// normal @p normal (`GpuLook.h`): the lamp's radiance, which the albedo does not scale
    inline Vec3 ReceivedSpecular(const LocalLight& lamp, const Vec3& point, const Vec3& normal, const Vec3& toViewer) {
        const Vec3 toLamp = lamp.position - point;
        const float falloff = LocalLightFalloff(toLamp.LengthSquared(), 1.0f / (lamp.range * lamp.range));
        const Vec4 color = ColorToLinear(lamp.color);
        return Vec3{color.x, color.y, color.z} * (lamp.intensity * GpuLook::LightSpecular(normal, toViewer, toLamp.Normalized()) * falloff * ConeShare(lamp, point));
    }

    /// What a white texture of @p tint shows under the linear light @p light, and under @p specular, which the texture does not scale
    inline Color Shown(const Vec3& light, const Color& tint = Color{255, 255, 255, 255}, const Vec3& specular = {}) {
        const Vec4 surface = ColorToLinear(tint);
        return {LinearToSrgb(surface.x * light.x + specular.x), LinearToSrgb(surface.y * light.y + specular.y), LinearToSrgb(surface.z * light.z + specular.z), 255};
    }

    inline const Vec3 kAmbientLight{kAmbient, kAmbient, kAmbient};
    inline const Vec3 kUp{0.0f, 0.0f, 1.0f};  ///< the normal of the Stage's plane, towards its camera

    /// Quads on the plane z = 0 seen straight from above, with no sun: what a picture shows beyond the ambient light is the lamps'
    struct Stage {
        explicit Stage(IRenderer& backend) {
            scene.camera.position = Vec3{0.0f, 0.0f, 8.0f};
            scene.camera.fovYRadians = 0.8f;
            scene.light.intensity = 0.0f;
            scene.ambient.intensity = kAmbient;
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
        }

        void AddQuad(const Vec2& center, const Vec2& half, const Material& material = {}) {
            scene.instances.push_back(MeshInstance{quad.Get(), material, Mat4::Translation(Vec3{center.x, center.y, 0.0f}) * Mat4::Scale(Vec3{half.x, half.y, 1.0f})});
        }

        PixelBuffer Capture(IRenderer& backend) {
            return CaptureFrame(backend, GpuShadow::kBackground, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
        }

        /// Judges the pixel that shows @p point: a surface with the normal @p normal under the ambient light and @p lamps
        void Expect(const PixelBuffer& image, const Vec3& point, const Vec3& normal, Span<const LocalLight> lamps) const {
            const Sample sample = SampleAt(scene.camera, point, kUp);
            const Vec3 toViewer = (scene.camera.position - sample.point).Normalized();
            Vec3 light = kAmbientLight;
            Vec3 specular = kAmbientLight * GpuLook::AmbientSpecular(normal, toViewer);
            for (const LocalLight& lamp : lamps) {
                light = light + Received(lamp, sample.point, normal);
                specular = specular + ReceivedSpecular(lamp, sample.point, normal, toViewer);
            }
            SCOPED_TRACE(::testing::Message() << "at (" << point.x << ", " << point.y << ")");
            ExpectPixel(image, sample.x, sample.y, Shown(light, Color{255, 255, 255, 255}, specular));
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    inline void ExpectAPointLightToFadeWithTheDistanceAndEndAtItsRange(IRenderer& backend) {
        Stage stage(backend);
        const LocalLight lamp{.position = Vec3{-1.0f, 0.0f, 1.5f}, .color = Color{255, 200, 120, 255}, .intensity = 1.5f, .range = 4.0f};
        stage.scene.localLights.push_back(lamp);
        stage.AddQuad({0.0f, 0.0f}, {5.0f, 4.0f});
        const PixelBuffer image = stage.Capture(backend);

        const Span<const LocalLight> lamps{stage.scene.localLights.data(), stage.scene.localLights.size()};
        // Under the lamp, aside of it, near the end of its range
        stage.Expect(image, Vec3{-1.0f, 0.0f, 0.0f}, kUp, lamps);
        stage.Expect(image, Vec3{0.5f, 0.0f, 0.0f}, kUp, lamps);
        stage.Expect(image, Vec3{1.7f, 0.0f, 0.0f}, kUp, lamps);
        // Past the range the inverse square alone would still show
        const Sample past = SampleAt(stage.scene.camera, Vec3{3.5f, 1.0f, 0.0f}, kUp);
        ASSERT_GT((past.point - lamp.position).Length(), lamp.range);
        stage.Expect(image, Vec3{3.5f, 1.0f, 0.0f}, kUp, {});
    }

    inline void ExpectASpotToLightItsConeAlone(IRenderer& backend) {
        Stage stage(backend);
        const Vec3 place{0.0f, 0.0f, 2.0f};
        const Vec3 aim{0.8f, -0.5f, 0.0f};
        constexpr float kInner = std::numbers::pi_v<float> / 6.0f;
        constexpr float kOuter = std::numbers::pi_v<float> / 3.0f;
        const LocalLight lamp{.position = place,
                              .color = Color{120, 220, 255, 255},
                              .intensity = 3.0f,
                              .range = 6.0f,
                              .cone = SpotCone{.direction = aim - place, .innerAngleRadians = kInner, .outerAngleRadians = kOuter}};
        stage.scene.localLights.push_back(lamp);
        stage.AddQuad({0.0f, 0.0f}, {5.0f, 4.0f});
        const PixelBuffer image = stage.Capture(backend);

        const Span<const LocalLight> lamps{stage.scene.localLights.data(), stage.scene.localLights.size()};
        const Vec3 between{1.9f, -0.5f, 0.0f};
        const Vec3 outside{-0.8f, 0.5f, 0.0f};  // the aim mirrored: lit if the axis were lost
        ASSERT_EQ(ConeShare(lamp, aim), 1.0f);
        ASSERT_GT(ConeShare(lamp, between), 0.0f);
        ASSERT_LT(ConeShare(lamp, between), 1.0f);
        ASSERT_EQ(ConeShare(lamp, outside), 0.0f);
        stage.Expect(image, aim, kUp, lamps);
        stage.Expect(image, between, kUp, lamps);
        stage.Expect(image, Vec3{0.0f, 0.0f, 0.0f}, kUp, lamps);
        stage.Expect(image, outside, kUp, lamps);
    }

    /// The lamps of the second quad are spread over the picture's list, so its indices fill both halves of both floats and the first quad's
    /// is not 0
    inline void ExpectEachInstanceOfADrawToTakeItsOwnLamps(IRenderer& backend) {
        Stage stage(backend);
        constexpr float kHeightOfLamps = 0.5f;
        constexpr float kRange = 1.5f;
        const auto lamp = [](float x, float y, const Color& color) { return LocalLight{.position = Vec3{x, y, kHeightOfLamps}, .color = color, .intensity = 0.2f, .range = kRange}; };
        const Array<LocalLight, 1> left{lamp(-2.2f, 0.0f, Color{255, 90, 60, 255})};
        const Array<LocalLight, 4> right{lamp(1.7f, 0.5f, Color{60, 255, 90, 255}), lamp(2.7f, 0.5f, Color{70, 90, 255, 255}), lamp(1.7f, -0.5f, Color{255, 230, 60, 255}),
                                         lamp(2.7f, -0.5f, Color{230, 60, 255, 255})};
        stage.scene.localLights = {right[0], left[0], right[1], right[2], right[3]};
        stage.AddQuad({-2.2f, 0.0f}, {1.0f, 1.0f});
        stage.AddQuad({2.2f, 0.0f}, {1.0f, 1.0f});

        backend.TakeRenderCounters();
        const PixelBuffer image = stage.Capture(backend);
        const RenderCounters counters = backend.TakeRenderCounters();
        EXPECT_EQ(counters.drawCalls, 1u);
        EXPECT_EQ(counters.localLights, 5u);

        stage.Expect(image, Vec3{-2.2f, 0.0f, 0.0f}, kUp, {left.data(), left.size()});
        stage.Expect(image, Vec3{-1.7f, 0.5f, 0.0f}, kUp, {left.data(), left.size()});
        for (const LocalLight& own : right) {
            stage.Expect(image, Vec3{own.position.x, own.position.y, 0.0f}, kUp, {right.data(), right.size()});
        }
    }

    /// Each in an unshadowed and a shadowed form. The skinned quad's lamp reaches it in its pose, not at rest
    inline void ExpectSurfaceAndSkinnedMeshesToTakeALocalLight(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Stage stage(backend);

        const Color leaning = GpuPass::kLeaningRed;
        const Array<uint8_t, kPixelChannels> texel{leaning.r, leaning.g, leaning.b, leaning.a};
        Material mapped;
        mapped.normalMap = backend.CreateDataTexture(texel.data(), 1, 1);
        ASSERT_TRUE(mapped.normalMap);
        stage.AddQuad({-2.0f, 0.0f}, {1.0f, 1.0f}, mapped);

        GpuPass::SkinnedQuads quads;
        quads.Add({0.0f, 0.0f}, {0.8f, 0.8f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> skinned = Mesh::CreateSkinned(*device, {quads.vertices.data(), quads.vertices.size()}, {quads.indices.data(), quads.indices.size()}, "skinned"_intern);
        ASSERT_TRUE(skinned);
        const Array<Mat4, 1> pose{Mat4::Translation(Vec3{2.0f, 0.0f, 0.0f})};
        stage.scene.instances.push_back(MeshInstance{skinned.Get(), Material{}, Mat4::Identity(), {pose.data(), pose.size()}});

        // To the side of the mapped quad, the way its normal map leans
        const Array<LocalLight, 1> overMapped{LocalLight{.position = Vec3{-1.0f, 0.0f, 1.0f}, .color = Color{255, 180, 90, 255}, .intensity = 0.8f, .range = 1.8f}};
        const Array<LocalLight, 1> overSkinned{LocalLight{.position = Vec3{2.6f, 0.0f, 1.0f}, .color = Color{90, 180, 255, 255}, .intensity = 0.8f, .range = 1.8f}};
        stage.scene.localLights = {overMapped[0], overSkinned[0]};
        // The normal map's u grows to +X on a quad of QuadData()
        const Vec3 leant = GpuPass::DecodeNormalTexel(leaning).Normalized();

        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            const PixelBuffer image = stage.Capture(backend);
            stage.Expect(image, Vec3{-2.0f, 0.0f, 0.0f}, leant, {overMapped.data(), overMapped.size()});
            stage.Expect(image, Vec3{2.0f, 0.0f, 0.0f}, kUp, {overSkinned.data(), overSkinned.size()});
            stage.Expect(image, Vec3{2.5f, 0.4f, 0.0f}, kUp, {overSkinned.data(), overSkinned.size()});
        }
        // The normal map is destroyed here, which a GPU still drawing with it does not allow
        backend.WaitIdle();
    }

    inline void ExpectALocalLightToAddInsideTheSunsShadow(IRenderer& backend) {
        GpuShadow::FloorScene floor(backend);
        floor.scene.light.direction = Vec3{0.0f, -1.0f, 0.0f};
        floor.scene.light.intensity = 0.4f;
        floor.scene.ambient.intensity = kAmbient;
        const LocalLight lamp{.position = Vec3{1.0f, 0.6f, 0.8f}, .color = Color{90, 150, 255, 255}, .intensity = 0.8f, .range = 4.0f};
        floor.scene.localLights.push_back(lamp);
        const PixelBuffer image = floor.Capture(backend);

        const Vec3 up{0.0f, 1.0f, 0.0f};
        const Vec4 sunColor = ColorToLinear(floor.scene.light.color);
        const Vec3 sun = Vec3{sunColor.x, sunColor.y, sunColor.z} * floor.scene.light.intensity;
        const Sample under = SampleAt(floor.scene.camera, floor.OnFloor(GpuShadow::kCubeCenter), up);
        const Vec3 toSun = -floor.scene.light.direction.Normalized();
        const auto specularAt = [&](const Vec3& point, bool sunReaches) {
            const Vec3 toViewer = (floor.scene.camera.position - point).Normalized();
            const Vec3 sunSpecular = sunReaches ? sun * GpuLook::LightSpecular(up, toViewer, toSun) : Vec3{};
            return kAmbientLight * GpuLook::AmbientSpecular(up, toViewer) + sunSpecular + ReceivedSpecular(lamp, point, up, toViewer);
        };
        ExpectPixel(image, under.x, under.y, Shown(kAmbientLight + Received(lamp, under.point, up), GpuShadow::kFloorTint, specularAt(under.point, false)));
        const Sample open = SampleAt(floor.scene.camera, Vec3{2.2f, 0.0f, 0.8f}, up);
        ExpectPixel(image, open.x, open.y, Shown(kAmbientLight + sun + Received(lamp, open.point, up), GpuShadow::kFloorTint, specularAt(open.point, true)));
    }

}  // namespace BECore::Tests::GpuLight
