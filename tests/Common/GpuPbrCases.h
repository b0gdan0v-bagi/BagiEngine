#pragma once

// The pictures of the metallic-roughness model under Renderer3D on a GPU backend. The tests of the backends call them, so they expect the same
// pixels of each: every case takes a started backend with a back buffer of GpuPbr::kWidth x kHeight. The expected colour is worked out by
// `PbrShading.h`, the CPU form of the model, from the scene's own light, camera and material.

#include <BECore/Renderer/Render3D/PbrShading.h>
#include <Common/GpuHdrCases.h>
#include <Common/GpuLightCases.h>

namespace BECore::Tests::GpuPbr {

    inline constexpr uint32_t kWidth = GpuLight::kWidth;
    inline constexpr uint32_t kHeight = GpuLight::kHeight;

    inline const Color kTint{200, 150, 90, 255};
    inline constexpr float kSun = 0.7f;
    inline constexpr float kRoughness = 0.6f;

    inline Vec3 Product(const Vec3& a, const Vec3& b) {
        return {a.x * b.x, a.y * b.y, a.z * b.z};
    }

    inline Vec3 Radiance(const Color& color, float intensity) {
        return ColorToLinear(color).XYZ() * intensity;
    }

    inline Color ToColor(const Vec3& linear) {
        return {LinearToSrgb(linear.x), LinearToSrgb(linear.y), LinearToSrgb(linear.z), 255};
    }

    /// The middle of pixel (@p x, @p y) as a point of the picture, x and y from -1 to 1, Y up
    inline Vec2 PixelMiddle(uint32_t x, uint32_t y) {
        return {(static_cast<float>(x) + 0.5f) / static_cast<float>(GpuLight::kWidth) * 2.0f - 1.0f, 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(GpuLight::kHeight) * 2.0f};
    }

    /// The pixel that shows @p point and the point of the plane through it, with the unit normal @p plane, that the middle of that pixel shows
    inline GpuLight::Sample SampleOn(const Camera3D& camera, const Vec3& point, const Vec3& plane) {
        const Vec3 ndc = Renderer3D::ViewProjection(camera, GpuLight::kAspect).TransformPoint(point);
        const auto x = static_cast<uint32_t>((ndc.x * 0.5f + 0.5f) * static_cast<float>(GpuLight::kWidth));
        const auto y = static_cast<uint32_t>((0.5f - ndc.y * 0.5f) * static_cast<float>(GpuLight::kHeight));
        const Ray3 ray = camera.MakeRay(PixelMiddle(x, y), GpuLight::kAspect);
        return {x, y, ray.origin + ray.direction * (Dot(point - ray.origin, plane) / Dot(ray.direction, plane))};
    }

    /// The point of the plane z = 0 that the middle of pixel (@p x, @p y) shows
    inline Vec3 PointAtPixel(const Camera3D& camera, uint32_t x, uint32_t y) {
        const Ray3 ray = camera.MakeRay(PixelMiddle(x, y), GpuLight::kAspect);
        return ray.origin + ray.direction * (-Dot(ray.origin, GpuLight::kUp) / Dot(ray.direction, GpuLight::kUp));
    }

    /// The largest difference of a channel
    inline int Distance(const Color& a, const Color& b) {
        return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
    }

    /// Whether a picture can tell the two apart: the colours of a case that must differ differ by more than the pixel tolerance
    inline bool Differ(const Color& a, const Color& b) {
        return Distance(a, b) > kPixelTolerance;
    }

    /// The texels the maps of a material give at a point; white is what a missing map reads, so a default leaves the factors alone
    struct MapTexels {
        Color metallicRoughness{255, 255, 255, 255};  ///< a data texel: roughness in green, metallic in blue
        Color occlusion{255, 255, 255, 255};          ///< a data texel: red
        Color emissive{255, 255, 255, 255};           ///< a colour texel, sRGB values
    };

    inline Vec3 DataTexel(const Color& texel) {
        constexpr float kByte = 255.0f;
        return {static_cast<float>(texel.r) / kByte, static_cast<float>(texel.g) / kByte, static_cast<float>(texel.b) / kByte};
    }

    /// The linear light that leaves a point of a quad of @p material under the sun (of which the shadow lets @p sunShare through), the ambient
    /// light and the local lights of @p scene, seen by its camera. The quad is white under its tint, as a material without a texture is.
    inline Vec3 Leaving(const Scene3D& scene, const Material& material, const Vec3& normal, const Vec3& point, float sunShare = 1.0f, const MapTexels& texels = {}) {
        const Vec2 metallicRoughness = PbrMetallicRoughness(material.metallic, material.roughness, DataTexel(texels.metallicRoughness));
        PbrSurface surface{.albedo = ColorToLinear(material.tint).XYZ(), .metallic = metallicRoughness.x, .roughness = metallicRoughness.y, .emissive = material.emissive};
        surface.emissive = PbrEmission(surface, ColorToLinear(texels.emissive).XYZ());
        const float occlusion = PbrOcclusion(material.occlusionStrength, DataTexel(texels.occlusion).x);
        const Vec3 toViewer = (scene.camera.position - point).Normalized();
        const Vec3 toSun = -scene.light.direction.Normalized();
        // The occlusion dims the ambient light alone
        Vec3 total = surface.emissive + Product(Radiance(scene.ambient.color, scene.ambient.intensity) * occlusion, PbrAmbientResponse(surface, normal, toViewer)) +
                     Product(Radiance(scene.light.color, scene.light.intensity) * sunShare, PbrLightResponse(surface, normal, toViewer, toSun));
        for (const LocalLight& lamp : scene.localLights) {
            const Vec3 toLamp = lamp.position - point;
            const float falloff = LocalLightFalloff(toLamp.LengthSquared(), 1.0f / (lamp.range * lamp.range));
            total = total + Product(Radiance(lamp.color, lamp.intensity) * (falloff * GpuLight::ConeShare(lamp, point)), PbrLightResponse(surface, normal, toViewer, toLamp.Normalized()));
        }
        return total;
    }

    /// The colour the picture must show where the quad of @p material, of the plane with the unit normal @p plane, is seen at @p point
    inline Color Expected(const GpuLight::Stage& stage, const Material& material, const Vec3& point, const Vec3& normal = GpuLight::kUp, const Vec3& plane = GpuLight::kUp, float sunShare = 1.0f,
                          const MapTexels& texels = {}) {
        return ToColor(Leaving(stage.scene, material, normal, SampleOn(stage.scene.camera, point, plane).point, sunShare, texels));
    }

    inline void ExpectSurface(const GpuLight::Stage& stage, const PixelBuffer& image, const Material& material, const Vec3& point, const Vec3& normal = GpuLight::kUp,
                              const Vec3& plane = GpuLight::kUp, const MapTexels& texels = {}, float sunShare = 1.0f) {
        const GpuLight::Sample sample = SampleOn(stage.scene.camera, point, plane);
        SCOPED_TRACE(::testing::Message() << "at (" << point.x << ", " << point.y << ")");
        ExpectPixel(image, sample.x, sample.y, ToColor(Leaving(stage.scene, material, normal, sample.point, sunShare, texels)));
    }

    inline Material MakeMaterial(float metallic, float roughness, const Vec3& emissive = {}) {
        Material material;
        material.tint = kTint;
        material.metallic = metallic;
        material.roughness = roughness;
        material.emissive = emissive;
        return material;
    }

    inline void LightWithTheSun(Scene3D& scene) {
        scene.light.direction = Vec3{-0.3f, -0.2f, -1.0f};
        scene.light.intensity = kSun;
    }

    /// Emission adds to what the light gives, may exceed 1 (the output keeps 1) and shows on a surface that nothing lights
    inline void ExpectAnEmissiveMaterialToAddItsColor(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        const Material glowing = MakeMaterial(0.0f, kRoughness, Vec3{0.3f, 0.1f, 0.0f});
        const Material blazing = MakeMaterial(0.0f, kRoughness, Vec3{4.0f, 0.5f, 0.0f});
        const Material plain = MakeMaterial(0.0f, kRoughness);
        const Vec3 atGlowing{-2.4f, 0.0f, 0.0f};
        const Vec3 atBlazing{0.0f, 0.0f, 0.0f};
        const Vec3 atPlain{2.4f, 0.0f, 0.0f};
        stage.AddQuad({atGlowing.x, atGlowing.y}, {1.0f, 1.0f}, glowing);
        stage.AddQuad({atBlazing.x, atBlazing.y}, {1.0f, 1.0f}, blazing);
        stage.AddQuad({atPlain.x, atPlain.y}, {1.0f, 1.0f}, plain);

        const PixelBuffer lit = stage.Capture(backend);
        ASSERT_GT(Expected(stage, glowing, atGlowing).g, Expected(stage, plain, atPlain).g);
        ExpectSurface(stage, lit, glowing, atGlowing);
        ExpectSurface(stage, lit, blazing, atBlazing);
        ExpectSurface(stage, lit, plain, atPlain);
        EXPECT_EQ(Expected(stage, blazing, atBlazing).r, 255);

        // Nothing lights the quads now: they show what they give off
        stage.scene.ambient.intensity = 0.0f;
        const PixelBuffer dark = stage.Capture(backend);
        ASSERT_GT(Expected(stage, glowing, atGlowing).r, 0);
        ExpectSurface(stage, dark, glowing, atGlowing);
        ExpectSurface(stage, dark, blazing, atBlazing);
        ExpectSurface(stage, dark, plain, atPlain);
        EXPECT_EQ(Distance(Expected(stage, plain, atPlain), Color{0, 0, 0, 255}), 0);
    }

    /// A metal has no diffuse: under the sun it keeps the specular and the ambient term of the model, and a half metal takes half of its diffuse
    inline void ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        LightWithTheSun(stage.scene);
        const Material dielectric = MakeMaterial(0.0f, kRoughness);
        const Material half = MakeMaterial(0.5f, kRoughness);
        const Material metal = MakeMaterial(1.0f, kRoughness);
        const Vec3 atDielectric{-2.4f, 0.0f, 0.0f};
        const Vec3 atHalf{0.0f, 0.0f, 0.0f};
        const Vec3 atMetal{2.4f, 0.0f, 0.0f};
        stage.AddQuad({atDielectric.x, atDielectric.y}, {1.0f, 1.0f}, dielectric);
        stage.AddQuad({atHalf.x, atHalf.y}, {1.0f, 1.0f}, half);
        stage.AddQuad({atMetal.x, atMetal.y}, {1.0f, 1.0f}, metal);

        const PixelBuffer image = stage.Capture(backend);
        // The three differ by more than the tolerance, so a metallic that the shader ignores shows
        ASSERT_TRUE(Differ(Expected(stage, dielectric, atDielectric), Expected(stage, half, atHalf)));
        ASSERT_TRUE(Differ(Expected(stage, half, atHalf), Expected(stage, metal, atMetal)));
        ExpectSurface(stage, image, dielectric, atDielectric);
        ExpectSurface(stage, image, half, atHalf);
        ExpectSurface(stage, image, metal, atMetal);
    }

    /// The factors belong to the instance: quads of one mesh and one texture are one draw and keep their own
    inline void ExpectEachInstanceOfADrawToTakeItsOwnFactors(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        LightWithTheSun(stage.scene);
        const Material matte = MakeMaterial(0.0f, 1.0f);
        const Material shiny = MakeMaterial(1.0f, 0.2f, Vec3{0.0f, 0.2f, 0.4f});
        const Vec3 atMatte{-1.5f, 0.0f, 0.0f};
        const Vec3 atShiny{1.5f, 0.0f, 0.0f};
        stage.AddQuad({atMatte.x, atMatte.y}, {1.0f, 1.0f}, matte);
        stage.AddQuad({atShiny.x, atShiny.y}, {1.0f, 1.0f}, shiny);

        backend.TakeRenderCounters();
        const PixelBuffer image = stage.Capture(backend);
        EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 1u);
        ASSERT_TRUE(Differ(Expected(stage, matte, atMatte), Expected(stage, shiny, atShiny)));
        ExpectSurface(stage, image, matte, atMatte);
        ExpectSurface(stage, image, shiny, atShiny);
    }

    /// A plain, a surface (a normal map that leaves the surface as it is) and a skinned instance, each in an unshadowed and a shadowed form.
    /// The sun is off, so that what shows is the ambient light and the emission, and no shadow decides the colour.
    inline void ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        GpuLight::Stage stage(backend);
        stage.scene.ambient.intensity = 0.4f;
        const Material factors = MakeMaterial(0.6f, 0.3f, Vec3{0.05f, 0.1f, 0.2f});

        Material plain = factors;
        const Vec3 atPlain{-2.5f, 0.0f, 0.0f};
        stage.AddQuad({atPlain.x, atPlain.y}, {1.0f, 1.0f}, plain);

        Material mapped = factors;
        const Array<uint8_t, kPixelChannels> flat{255, 255, 255, 255};
        mapped.normalMap = backend.CreateDataTexture(flat.data(), 1, 1);
        ASSERT_TRUE(mapped.normalMap);
        mapped.normalScale = 0.0f;
        const Vec3 atMapped{0.0f, 0.0f, 0.0f};
        stage.AddQuad({atMapped.x, atMapped.y}, {1.0f, 1.0f}, mapped);

        GpuPass::SkinnedQuads quads;
        quads.Add({0.0f, 0.0f}, {1.0f, 1.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> skinned = Mesh::CreateSkinned(*device, {quads.vertices.data(), quads.vertices.size()}, {quads.indices.data(), quads.indices.size()}, "skinned"_intern);
        ASSERT_TRUE(skinned);
        const Vec3 atSkinned{2.5f, 0.0f, 0.0f};
        const Array<Mat4, 1> pose{Mat4::Translation(atSkinned)};
        stage.scene.instances.push_back(MeshInstance{skinned.Get(), factors, Mat4::Identity(), {pose.data(), pose.size()}});

        ASSERT_TRUE(Differ(Expected(stage, factors, atPlain), Expected(stage, MakeMaterial(0.0f, 1.0f), atPlain)));
        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            const PixelBuffer image = stage.Capture(backend);
            ExpectSurface(stage, image, plain, atPlain);
            ExpectSurface(stage, image, mapped, atMapped);
            ExpectSurface(stage, image, factors, atSkinned);
        }
        // The normal map is destroyed here, which a GPU still drawing with it does not allow
        backend.WaitIdle();
    }

    // ---- The specular term ----

    inline constexpr float kSmooth = 0.5f;      ///< a roughness whose highlight is narrow enough to find and wide enough not to saturate
    inline constexpr float kRoughMetal = 0.7f;  ///< a metal's F0 is its colour, so its highlight needs more roughness to stay under 1
    inline const Vec3 kMirror{2.0f, 0.0f, 0.0f};
    inline constexpr int kPeakSlack = 8;
    inline constexpr uint32_t kRowEdge = 4;
    inline constexpr uint32_t kRowStride = 4;

    /// The direction the sun shines along so that a viewer at @p eye sees its mirror image in a surface with the unit normal @p normal at
    /// @p point: there the half vector is the normal and the highlight peaks
    inline Vec3 SunToMirrorAt(const Vec3& eye, const Vec3& point, const Vec3& normal) {
        const Vec3 toViewer = (eye - point).Normalized();
        return -(normal * (2.0f * Dot(normal, toViewer)) - toViewer);
    }

    /// Where a viewer at @p eye sees the mirror image of a lamp at @p lamp in the plane z = 0
    inline Vec3 MirrorOnFloor(const Vec3& eye, const Vec3& lamp) {
        const float along = eye.z / (eye.z + lamp.z);
        return {eye.x + (lamp.x - eye.x) * along, eye.y + (lamp.y - eye.y) * along, 0.0f};
    }

    /// What the reference says of the pixels of the row @p y
    struct RowProfile {
        uint32_t brightestX = 0;
        int lowest = 255;  ///< of the green channel
        int highest = 0;
    };

    /// Judges every few pixels of the row @p y against the reference and tells the shape of the reference over all of them
    inline RowProfile ExpectRow(const GpuLight::Stage& stage, const PixelBuffer& image, const Material& material, uint32_t y) {
        RowProfile profile;
        float brightest = -1.0f;
        for (uint32_t x = kRowEdge; x < GpuLight::kWidth - kRowEdge; ++x) {
            const Vec3 light = Leaving(stage.scene, material, GpuLight::kUp, PointAtPixel(stage.scene.camera, x, y));
            const Color shown = ToColor(light);
            if (light.y > brightest) {
                brightest = light.y;
                profile.brightestX = x;
            }
            profile.lowest = std::min<int>(profile.lowest, shown.g);
            profile.highest = std::max<int>(profile.highest, shown.g);
            if ((x - kRowEdge) % kRowStride == 0) {
                SCOPED_TRACE(::testing::Message() << "pixel (" << x << ", " << y << ")");
                ExpectPixel(image, x, y, shown);
            }
        }
        return profile;
    }

    /// The highlight of the sun on a smooth dielectric is a hump around the point where the half vector is the normal; a rough one has none
    inline void ExpectTheSunsHighlightToPeakWhereTheHalfVectorMeetsTheNormal(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        stage.scene.light.direction = SunToMirrorAt(stage.scene.camera.position, kMirror, GpuLight::kUp);
        stage.scene.light.intensity = kSun;
        const Material smooth = MakeMaterial(0.0f, kSmooth);
        const Material rough = MakeMaterial(0.0f, 1.0f);
        stage.AddQuad({0.0f, 0.0f}, {5.0f, 4.0f}, smooth);
        const GpuLight::Sample peak = GpuLight::SampleAt(stage.scene.camera, kMirror, GpuLight::kUp);

        const PixelBuffer shiny = stage.Capture(backend);
        const RowProfile hump = ExpectRow(stage, shiny, smooth, peak.y);
        // The visibility and the Fresnel terms tilt the top of the hump a little: a few pixels of a hump that is some thirty wide on each side
        EXPECT_NEAR(static_cast<int>(hump.brightestX), static_cast<int>(peak.x), kPeakSlack);
        EXPECT_GT(hump.highest - hump.lowest, 6 * kPixelTolerance) << "the case cannot tell a highlight from none";

        stage.scene.instances[0].material = rough;
        const PixelBuffer dull = stage.Capture(backend);
        const RowProfile flat = ExpectRow(stage, dull, rough, peak.y);
        EXPECT_LE(flat.highest - flat.lowest, 2 * kPixelTolerance);
    }

    /// A metal has no diffuse, so the sun gives it a highlight and little else, and it tints both that and the ambient light with its colour
    inline void ExpectAMetalToTintItsHighlightAndItsAmbientAndHaveNoDiffuse(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        stage.scene.light.direction = SunToMirrorAt(stage.scene.camera.position, kMirror, GpuLight::kUp);
        stage.scene.light.intensity = kSun;
        const Material metal = MakeMaterial(1.0f, kRoughMetal);
        const Material dielectric = MakeMaterial(0.0f, kRoughMetal);
        const Vec3 offPeak{-2.4f, 0.0f, 0.0f};
        stage.AddQuad({0.0f, 0.0f}, {5.0f, 4.0f}, metal);

        const PixelBuffer metalImage = stage.Capture(backend);
        ExpectSurface(stage, metalImage, metal, kMirror);
        ExpectSurface(stage, metalImage, metal, offPeak);
        stage.scene.instances[0].material = dielectric;
        const PixelBuffer dielectricImage = stage.Capture(backend);
        ExpectSurface(stage, dielectricImage, dielectric, kMirror);
        ExpectSurface(stage, dielectricImage, dielectric, offPeak);

        // Both pictures matched their references, so what tells a metal's lighting from a dielectric's, the missing diffuse, is in them
        EXPECT_TRUE(Differ(Expected(stage, metal, offPeak), Expected(stage, dielectric, offPeak)));
        EXPECT_TRUE(Differ(Expected(stage, metal, kMirror), Expected(stage, dielectric, kMirror)));

        stage.scene.light.intensity = 0.0f;
        stage.scene.instances[0].material = metal;
        const PixelBuffer ambientOnly = stage.Capture(backend);
        ExpectSurface(stage, ambientOnly, metal, kMirror);
        const Color tinted = Expected(stage, metal, kMirror);
        EXPECT_GT(tinted.r, tinted.b + 4 * kPixelTolerance) << "the metal's ambient light carries its colour";
    }

    /// One scene, two cameras, two highlights: the half vector depends on where the viewer is
    inline void ExpectTheHighlightToFollowTheCamera(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        stage.scene.light.direction = SunToMirrorAt(stage.scene.camera.position, kMirror, GpuLight::kUp);
        stage.scene.light.intensity = kSun;
        const Material smooth = MakeMaterial(0.0f, kSmooth);
        stage.AddQuad({0.0f, 0.0f}, {6.0f, 5.0f}, smooth);
        const Vec3 straight = stage.scene.camera.position;
        const Vec3 aside{straight.x - 3.0f, straight.y, straight.z};
        const Vec3 asideMirror{kMirror.x - 3.0f, 0.0f, 0.0f};  // the viewer moved by 3, so the point that mirrors the sun to it moved by 3

        const PixelBuffer fromStraight = stage.Capture(backend);
        ExpectSurface(stage, fromStraight, smooth, kMirror);
        ExpectSurface(stage, fromStraight, smooth, asideMirror);
        const Color straightAtMirror = Expected(stage, smooth, kMirror);
        const Color straightAtAside = Expected(stage, smooth, asideMirror);

        stage.scene.camera.position = aside;
        const PixelBuffer fromAside = stage.Capture(backend);
        ExpectSurface(stage, fromAside, smooth, kMirror);
        ExpectSurface(stage, fromAside, smooth, asideMirror);
        EXPECT_TRUE(Differ(straightAtMirror, Expected(stage, smooth, kMirror)));
        EXPECT_TRUE(Differ(straightAtAside, Expected(stage, smooth, asideMirror)));
    }

    /// The lamps' highlights: a point lamp's peaks where it is mirrored to the camera, a spot's is multiplied by its cone, and what the cone
    /// leaves dark has none
    inline void ExpectALocalLampToGiveAHighlightThatItsConeMultiplies(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        const Material smooth = MakeMaterial(0.0f, kSmooth);
        stage.AddQuad({0.0f, 0.0f}, {6.0f, 5.0f}, smooth);
        const Vec3 eye = stage.scene.camera.position;

        const LocalLight point{.position = Vec3{-1.0f, 0.0f, 1.5f}, .color = Color{255, 200, 120, 255}, .intensity = 1.5f, .range = 4.0f};
        stage.scene.localLights.push_back(point);
        const Vec3 pointMirror = MirrorOnFloor(eye, point.position);
        const PixelBuffer lamp = stage.Capture(backend);
        const Vec3 pointSurface = SampleOn(stage.scene.camera, pointMirror, GpuLight::kUp).point;
        const PbrSurface surface{.albedo = ColorToLinear(smooth.tint).XYZ(), .roughness = smooth.roughness};
        const float specular = PbrSpecularResponse(surface, GpuLight::kUp, (eye - pointSurface).Normalized(), (point.position - pointSurface).Normalized()).y;
        EXPECT_GT(specular * point.intensity, 0.1f) << "the case cannot tell a highlight from none";
        ExpectSurface(stage, lamp, smooth, pointMirror);
        ExpectSurface(stage, lamp, smooth, Vec3{point.position.x, point.position.y, 0.0f});
        ExpectSurface(stage, lamp, smooth, Vec3{1.4f, 0.8f, 0.0f});

        constexpr float kInner = std::numbers::pi_v<float> / 9.0f;
        constexpr float kOuter = std::numbers::pi_v<float> / 3.0f;
        const LocalLight spot{.position = Vec3{-2.0f, 0.0f, 2.0f},
                              .color = Color{120, 220, 255, 255},
                              .intensity = 3.0f,
                              .range = 6.0f,
                              .cone = SpotCone{.direction = Vec3{-0.9f, 0.0f, 0.0f} - Vec3{-2.0f, 0.0f, 2.0f}, .innerAngleRadians = kInner, .outerAngleRadians = kOuter}};
        stage.scene.localLights = {spot};
        const Vec3 spotMirror = MirrorOnFloor(eye, spot.position);
        const Vec3 beyond{2.5f, 0.0f, 0.0f};
        ASSERT_GT(GpuLight::ConeShare(spot, spotMirror), 0.0f);
        ASSERT_LT(GpuLight::ConeShare(spot, spotMirror), 1.0f);
        ASSERT_EQ(GpuLight::ConeShare(spot, beyond), 0.0f);
        const PixelBuffer coned = stage.Capture(backend);
        ExpectSurface(stage, coned, smooth, spotMirror);
        ExpectSurface(stage, coned, smooth, beyond);
        const Color withCone = Expected(stage, smooth, spotMirror);

        stage.scene.localLights[0].cone.reset();
        const PixelBuffer round = stage.Capture(backend);
        ExpectSurface(stage, round, smooth, spotMirror);
        EXPECT_TRUE(Differ(withCone, Expected(stage, smooth, spotMirror)));
    }

    /// The sun's shadow takes its highlight and its diffuse light and leaves the ambient light, specular term included: a metal floor shows
    /// nothing else of the ambient
    inline void ExpectAShadowToTakeTheSunsHighlightAndKeepTheAmbientSpecular(IRenderer& backend) {
        GpuShadow::FloorScene floor(backend);
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const Vec3 where{0.0f, 0.0f, 0.0f};
        floor.scene.light.direction = SunToMirrorAt(floor.scene.camera.position, where, up);
        floor.scene.light.intensity = kSun;
        floor.scene.ambient.intensity = GpuLight::kAmbient;
        Material& ground = floor.scene.instances[0].material;
        ground.metallic = 1.0f;
        ground.roughness = 0.8f;
        const Vec3 toSun = -floor.scene.light.direction.Normalized();

        // The cube is on the way from the point to the sun, then away from it
        floor.scene.instances[1].model = Mat4::Translation(where + toSun * (GpuShadow::kCubeCenter.y / toSun.y));
        const Color shadowed = ToColor(Leaving(floor.scene, ground, up, where, 0.0f));
        const PixelBuffer inShadow = floor.Capture(backend);
        floor.ExpectAt(inShadow, where, shadowed);

        floor.scene.instances[1].model = Mat4::Translation(Vec3{3.0f, GpuShadow::kCubeCenter.y, 3.0f});
        const Color lit = ToColor(Leaving(floor.scene, ground, up, where));
        const PixelBuffer inLight = floor.Capture(backend);
        floor.ExpectAt(inLight, where, lit);

        EXPECT_TRUE(Differ(shadowed, lit));
        EXPECT_GT(shadowed.g, 6 * kPixelTolerance) << "the shadowed metal keeps the ambient specular term";
    }

    /// A normal map and a skin give the surface the normal they make, not the quad's: each shows its highlight where its own half vector
    /// meets it, and the geometric normal would show another colour there
    inline void ExpectNormalMappedAndSkinnedMeshesToRespondWithTheirOwnNormal(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        GpuLight::Stage stage(backend);
        const Color leaning{200, 128, 225, 255};
        const Vec3 lean = GpuPass::DecodeNormalTexel(leaning).Normalized();
        const Array<uint8_t, kPixelChannels> texel{leaning.r, leaning.g, leaning.b, leaning.a};
        const Material smooth = MakeMaterial(0.0f, kSmooth);

        Material mapped = smooth;
        mapped.normalMap = backend.CreateDataTexture(texel.data(), 1, 1);
        ASSERT_TRUE(mapped.normalMap);
        const Vec3 atMapped{-2.5f, 0.0f, 0.0f};
        stage.AddQuad({atMapped.x, atMapped.y}, {1.0f, 1.0f}, mapped);
        stage.scene.light.direction = SunToMirrorAt(stage.scene.camera.position, atMapped, lean);
        stage.scene.light.intensity = kSun;

        // The pose turns the quad about Y until the sun's half vector at its middle is its normal
        const Vec3 atSkinned{2.5f, 0.0f, 0.0f};
        const Vec3 half = (-stage.scene.light.direction.Normalized() + (stage.scene.camera.position - atSkinned).Normalized()).Normalized();
        const float tilt = std::atan2(half.x, half.z);
        const Vec3 tilted{std::sin(tilt), 0.0f, std::cos(tilt)};
        GpuPass::SkinnedQuads quads;
        quads.Add({0.0f, 0.0f}, {1.0f, 1.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> skinned = Mesh::CreateSkinned(*device, {quads.vertices.data(), quads.vertices.size()}, {quads.indices.data(), quads.indices.size()}, "skinned"_intern);
        ASSERT_TRUE(skinned);
        const Array<Mat4, 1> pose{Mat4::Translation(atSkinned) * Mat4::RotationY(tilt)};
        stage.scene.instances.push_back(MeshInstance{skinned.Get(), smooth, Mat4::Identity(), {pose.data(), pose.size()}});

        ASSERT_TRUE(Differ(Expected(stage, mapped, atMapped, lean), Expected(stage, mapped, atMapped)));
        ASSERT_TRUE(Differ(Expected(stage, smooth, atSkinned, tilted, tilted), Expected(stage, smooth, atSkinned, GpuLight::kUp, tilted)));
        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            const PixelBuffer image = stage.Capture(backend);
            ExpectSurface(stage, image, mapped, atMapped, lean);
            ExpectSurface(stage, image, smooth, atSkinned, tilted, tilted);
        }
        // The normal map is destroyed here, which a GPU still drawing with it does not allow
        backend.WaitIdle();
    }

    /// A back face of a double-sided mesh responds with the normal turned round: the sun on its own side gives it the highlight, the sun on
    /// the far side gives it nothing
    inline void ExpectABackFaceToRespondWithTheNormalTurnedRound(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        Material material = MakeMaterial(0.0f, kSmooth);
        material.doubleSided = true;
        stage.scene.instances.push_back(MeshInstance{stage.quad.Get(), material, Mat4::RotationY(std::numbers::pi_v<float>) * Mat4::Scale(Vec3{5.0f, 4.0f, 1.0f})});
        const Vec3 offPeak{-2.4f, 0.0f, 0.0f};
        const Vec3 fromBehind{0.25f, 0.0f, 1.0f};  // the way a sun shines that stands behind the quad

        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            stage.scene.light.intensity = kSun;
            stage.scene.light.direction = SunToMirrorAt(stage.scene.camera.position, kMirror, GpuLight::kUp);
            const PixelBuffer ownSide = stage.Capture(backend);
            ExpectSurface(stage, ownSide, material, kMirror);
            ExpectSurface(stage, ownSide, material, offPeak);
            const Color shown = Expected(stage, material, kMirror);

            stage.scene.light.direction = fromBehind;
            const PixelBuffer farSide = stage.Capture(backend);
            ExpectSurface(stage, farSide, material, kMirror);
            ExpectSurface(stage, farSide, material, offPeak);
            EXPECT_TRUE(Differ(shown, Expected(stage, material, kMirror)));
        }
    }

    // ---- The maps ----

    inline constexpr uint32_t kMapSide = 4;

    /// A square texture whose left half is @p left and whose right half is @p right, each wide enough that a point well inside it reads that
    /// colour alone (the quad of a case shows it at its size or larger, so no mip level mixes the halves)
    inline IntrusivePtr<ITexture> MakeHalves(IRenderer& backend, const Color& left, const Color& right, bool data) {
        Vector<uint8_t> pixels;
        for (uint32_t row = 0; row < kMapSide; ++row) {
            for (uint32_t column = 0; column < kMapSide; ++column) {
                const Color& texel = column < kMapSide / 2 ? left : right;
                pixels.insert(pixels.end(), {texel.r, texel.g, texel.b, texel.a});
            }
        }
        IntrusivePtr<ITexture> texture = data ? backend.CreateDataTexture(pixels.data(), kMapSide, kMapSide) : backend.CreateTexture(pixels.data(), kMapSide, kMapSide);
        EXPECT_TRUE(texture);
        return texture;
    }

    inline IntrusivePtr<ITexture> MakeFlat(IRenderer& backend, const Color& texel, bool data) {
        return MakeHalves(backend, texel, texel, data);
    }

    /// The metallic-roughness map gives each half of one quad the metallic and the roughness of its texel, times the factors; red is not read
    inline void ExpectAMetallicRoughnessMapToTakeTheFactorsOfItsTexels(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        LightWithTheSun(stage.scene);
        const MapTexels roughDielectric{.metallicRoughness = Color{90, 255, 0, 255}};
        const MapTexels smoothMetal{.metallicRoughness = Color{10, 80, 255, 255}};
        const IntrusivePtr<ITexture> map = MakeHalves(backend, roughDielectric.metallicRoughness, smoothMetal.metallicRoughness, true);
        ASSERT_TRUE(map);
        Material full = MakeMaterial(1.0f, 1.0f);
        full.metallicRoughnessMap = map;
        Material halved = MakeMaterial(0.5f, 0.5f);
        halved.metallicRoughnessMap = map;
        const Vec3 fullCenter{-2.4f, 0.0f, 0.0f};
        const Vec3 halvedCenter{2.4f, 0.0f, 0.0f};
        constexpr float kHalfSide = 1.5f;
        constexpr float kInside = 0.75f;
        stage.AddQuad({fullCenter.x, fullCenter.y}, {kHalfSide, kHalfSide}, full);
        stage.AddQuad({halvedCenter.x, halvedCenter.y}, {kHalfSide, kHalfSide}, halved);

        const Vec3 onRough = fullCenter - Vec3{kInside, 0.0f, 0.0f};
        const Vec3 onMetal = fullCenter + Vec3{kInside, 0.0f, 0.0f};
        ASSERT_TRUE(Differ(Expected(stage, full, onRough, GpuLight::kUp, GpuLight::kUp, 1.0f, roughDielectric), Expected(stage, full, onMetal, GpuLight::kUp, GpuLight::kUp, 1.0f, smoothMetal)));
        ASSERT_TRUE(Differ(Expected(stage, full, onMetal, GpuLight::kUp, GpuLight::kUp, 1.0f, smoothMetal),
                           Expected(stage, halved, halvedCenter + Vec3{kInside, 0.0f, 0.0f}, GpuLight::kUp, GpuLight::kUp, 1.0f, smoothMetal)));
        const PixelBuffer image = stage.Capture(backend);
        ExpectSurface(stage, image, full, onRough, GpuLight::kUp, GpuLight::kUp, roughDielectric);
        ExpectSurface(stage, image, full, onMetal, GpuLight::kUp, GpuLight::kUp, smoothMetal);
        ExpectSurface(stage, image, halved, halvedCenter - Vec3{kInside, 0.0f, 0.0f}, GpuLight::kUp, GpuLight::kUp, roughDielectric);
        ExpectSurface(stage, image, halved, halvedCenter + Vec3{kInside, 0.0f, 0.0f}, GpuLight::kUp, GpuLight::kUp, smoothMetal);
        backend.WaitIdle();
    }

    /// The occlusion map dims the ambient light alone: the sun, and the emission, are as without it. Strength 0 ignores the map, and 0.5 takes
    /// the middle way to the texel.
    inline void ExpectTheOcclusionMapToDimTheAmbientLightAlone(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        LightWithTheSun(stage.scene);
        stage.scene.ambient.intensity = 0.3f;
        const MapTexels dark{.occlusion = Color{0, 200, 50, 255}};
        const MapTexels dim{.occlusion = Color{128, 30, 220, 255}};
        const IntrusivePtr<ITexture> map = MakeHalves(backend, dark.occlusion, dim.occlusion, true);
        ASSERT_TRUE(map);
        Material full = MakeMaterial(0.0f, kRoughness, Vec3{0.05f, 0.1f, 0.0f});
        full.occlusionMap = map;
        Material none = full;
        none.occlusionStrength = 0.0f;
        Material half = full;
        half.occlusionStrength = 0.5f;
        constexpr float kHalfSide = 1.0f;
        constexpr float kInside = 0.5f;
        const Array<Vec3, 3> centers{Vec3{-3.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 0.0f}, Vec3{3.0f, 0.0f, 0.0f}};
        stage.AddQuad({centers[0].x, 0.0f}, {kHalfSide, kHalfSide}, full);
        stage.AddQuad({centers[1].x, 0.0f}, {kHalfSide, kHalfSide}, none);
        stage.AddQuad({centers[2].x, 0.0f}, {kHalfSide, kHalfSide}, half);

        const Vec3 aside{kInside, 0.0f, 0.0f};
        const Material unmapped = MakeMaterial(0.0f, kRoughness, Vec3{0.05f, 0.1f, 0.0f});
        ASSERT_TRUE(Differ(Expected(stage, full, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, dark), Expected(stage, unmapped, centers[0] - aside)));
        ASSERT_TRUE(Differ(Expected(stage, full, centers[0] + aside, GpuLight::kUp, GpuLight::kUp, 1.0f, dim), Expected(stage, full, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, dark)));
        ASSERT_TRUE(Differ(Expected(stage, half, centers[2] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, dark), Expected(stage, full, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, dark)));
        // Strength 0 is the surface without a map
        ASSERT_FALSE(Differ(Expected(stage, none, centers[1] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, dark), Expected(stage, unmapped, centers[1] - aside)));
        const PixelBuffer image = stage.Capture(backend);
        ExpectSurface(stage, image, full, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, dark);
        ExpectSurface(stage, image, full, centers[0] + aside, GpuLight::kUp, GpuLight::kUp, dim);
        ExpectSurface(stage, image, none, centers[1] - aside, GpuLight::kUp, GpuLight::kUp, dark);
        ExpectSurface(stage, image, none, centers[1] + aside, GpuLight::kUp, GpuLight::kUp, dim);
        ExpectSurface(stage, image, half, centers[2] - aside, GpuLight::kUp, GpuLight::kUp, dark);
        ExpectSurface(stage, image, half, centers[2] + aside, GpuLight::kUp, GpuLight::kUp, dim);
        backend.WaitIdle();
    }

    /// The emissive map times the factor, per channel: a coloured texel gives a coloured glow, a factor above 1 is not held back by the map,
    /// and a black factor shows nothing whatever the map says
    inline void ExpectTheEmissiveMapToMultiplyTheFactorPerChannel(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        const MapTexels warm{.emissive = Color{255, 128, 64, 255}};
        const MapTexels cool{.emissive = Color{40, 200, 255, 255}};
        const IntrusivePtr<ITexture> map = MakeHalves(backend, warm.emissive, cool.emissive, false);
        ASSERT_TRUE(map);
        Material glowing = MakeMaterial(0.0f, kRoughness, Vec3{0.5f, 0.5f, 0.5f});
        glowing.emissiveMap = map;
        Material blazing = MakeMaterial(0.0f, kRoughness, Vec3{2.0f, 2.0f, 2.0f});
        blazing.emissiveMap = map;
        Material black = MakeMaterial(0.0f, kRoughness);
        black.emissiveMap = map;
        const Material unmapped = MakeMaterial(0.0f, kRoughness);
        constexpr float kHalfSide = 1.0f;
        constexpr float kInside = 0.5f;
        const Array<Vec3, 3> centers{Vec3{-3.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 0.0f}, Vec3{3.0f, 0.0f, 0.0f}};
        stage.AddQuad({centers[0].x, 0.0f}, {kHalfSide, kHalfSide}, glowing);
        stage.AddQuad({centers[1].x, 0.0f}, {kHalfSide, kHalfSide}, blazing);
        stage.AddQuad({centers[2].x, 0.0f}, {kHalfSide, kHalfSide}, black);

        const Vec3 aside{kInside, 0.0f, 0.0f};
        ASSERT_TRUE(
            Differ(Expected(stage, glowing, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, warm), Expected(stage, glowing, centers[0] + aside, GpuLight::kUp, GpuLight::kUp, 1.0f, cool)));
        ASSERT_TRUE(Differ(Expected(stage, glowing, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, warm), Expected(stage, unmapped, centers[0] - aside)));
        // The factor above 1 survives the texel: the green channel of the blazing half is above the texel's and below the output's top
        const Color passed = Expected(stage, blazing, centers[1] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, warm);
        ASSERT_LT(passed.g, 255);
        ASSERT_TRUE(Differ(passed, Expected(stage, glowing, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, warm)));
        ASSERT_FALSE(Differ(Expected(stage, black, centers[2] - aside, GpuLight::kUp, GpuLight::kUp, 1.0f, warm), Expected(stage, unmapped, centers[2] - aside)));
        const PixelBuffer image = stage.Capture(backend);
        ExpectSurface(stage, image, glowing, centers[0] - aside, GpuLight::kUp, GpuLight::kUp, warm);
        ExpectSurface(stage, image, glowing, centers[0] + aside, GpuLight::kUp, GpuLight::kUp, cool);
        ExpectSurface(stage, image, blazing, centers[1] - aside, GpuLight::kUp, GpuLight::kUp, warm);
        ExpectSurface(stage, image, blazing, centers[1] + aside, GpuLight::kUp, GpuLight::kUp, cool);
        ExpectSurface(stage, image, black, centers[2] - aside, GpuLight::kUp, GpuLight::kUp, warm);
        backend.WaitIdle();
    }

    /// Every map on the shadowed shaders (seven numbered slots) and on a skinned instance, with a shadow falling on part of the plane: the maps and the
    /// shadow map do not shift each other's slots. Each map is one value, so a map read from the wrong slot gives a wrong colour.
    inline void ExpectEveryMapToWorkBesideTheShadowMapAndOnASkinnedInstance(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        GpuLight::Stage stage(backend);
        stage.scene.light.direction = Vec3{-1.0f, 0.0f, -1.0f};
        stage.scene.light.intensity = kSun;
        stage.scene.ambient.intensity = 0.3f;

        const MapTexels texels{.metallicRoughness = Color{77, 153, 204, 255}, .occlusion = Color{100, 0, 0, 255}, .emissive = Color{200, 120, 40, 255}};
        Material mapped = MakeMaterial(1.0f, 1.0f, Vec3{0.6f, 0.6f, 0.6f});
        mapped.metallicRoughnessMap = MakeFlat(backend, texels.metallicRoughness, true);
        mapped.occlusionMap = MakeFlat(backend, texels.occlusion, true);
        mapped.emissiveMap = MakeFlat(backend, texels.emissive, false);
        ASSERT_TRUE(mapped.metallicRoughnessMap);
        ASSERT_TRUE(mapped.occlusionMap);
        ASSERT_TRUE(mapped.emissiveMap);

        // The floor and a caster above it: the caster's shadow lies at the floor's x = -2.4, away from the points the floor is judged at
        const Vec3 floorCenter{-2.3f, 0.0f, 0.0f};
        stage.AddQuad({floorCenter.x, floorCenter.y}, {2.2f, 3.0f}, mapped);
        stage.scene.instances.push_back(MeshInstance{stage.quad.Get(), Material{}, Mat4::Translation(Vec3{-0.4f, 0.0f, 2.0f}) * Mat4::Scale(Vec3{0.6f, 0.6f, 1.0f})});
        const Vec3 inShadow{-2.4f, 0.0f, 0.0f};
        const Vec3 inLight{-3.9f, 0.0f, 0.0f};

        GpuPass::SkinnedQuads quads;
        quads.Add({0.0f, 0.0f}, {1.0f, 1.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> skinned = Mesh::CreateSkinned(*device, {quads.vertices.data(), quads.vertices.size()}, {quads.indices.data(), quads.indices.size()}, "skinned"_intern);
        ASSERT_TRUE(skinned);
        const Vec3 atSkinned{2.5f, 0.0f, 0.0f};
        const Array<Mat4, 1> pose{Mat4::Translation(atSkinned)};
        stage.scene.instances.push_back(MeshInstance{skinned.Get(), mapped, Mat4::Identity(), {pose.data(), pose.size()}});

        const Material factorsOnly = MakeMaterial(1.0f, 1.0f, Vec3{0.6f, 0.6f, 0.6f});
        ASSERT_TRUE(Differ(Expected(stage, mapped, inLight, GpuLight::kUp, GpuLight::kUp, 1.0f, texels), Expected(stage, factorsOnly, inLight)));
        ASSERT_TRUE(Differ(Expected(stage, mapped, inShadow, GpuLight::kUp, GpuLight::kUp, 0.0f, texels), Expected(stage, mapped, inLight, GpuLight::kUp, GpuLight::kUp, 1.0f, texels)));
        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            const PixelBuffer image = stage.Capture(backend);
            ExpectSurface(stage, image, mapped, inLight, GpuLight::kUp, GpuLight::kUp, texels);
            ExpectSurface(stage, image, mapped, inShadow, GpuLight::kUp, GpuLight::kUp, texels, shadowed ? 0.0f : 1.0f);
            ExpectSurface(stage, image, mapped, atSkinned, GpuLight::kUp, GpuLight::kUp, texels);
        }
        backend.WaitIdle();
    }

    /// Two instances of one mesh whose maps differ are two draws and each shows its own map, side by side in one frame
    inline void ExpectInstancesWithDifferentMapsToShowTheirOwn(IRenderer& backend) {
        GpuLight::Stage stage(backend);
        LightWithTheSun(stage.scene);
        const MapTexels rough{.metallicRoughness = Color{255, 255, 0, 255}};
        const MapTexels metal{.metallicRoughness = Color{255, 90, 255, 255}};
        Material first = MakeMaterial(1.0f, 1.0f);
        first.metallicRoughnessMap = MakeFlat(backend, rough.metallicRoughness, true);
        Material second = MakeMaterial(1.0f, 1.0f);
        second.metallicRoughnessMap = MakeFlat(backend, metal.metallicRoughness, true);
        ASSERT_TRUE(first.metallicRoughnessMap);
        ASSERT_TRUE(second.metallicRoughnessMap);
        const Vec3 atFirst{-1.8f, 0.0f, 0.0f};
        const Vec3 atSecond{1.8f, 0.0f, 0.0f};
        stage.AddQuad({atFirst.x, atFirst.y}, {1.0f, 1.0f}, first);
        stage.AddQuad({atSecond.x, atSecond.y}, {1.0f, 1.0f}, second);

        ASSERT_TRUE(Differ(Expected(stage, first, atFirst, GpuLight::kUp, GpuLight::kUp, 1.0f, rough), Expected(stage, second, atSecond, GpuLight::kUp, GpuLight::kUp, 1.0f, metal)));
        backend.TakeRenderCounters();
        const PixelBuffer image = stage.Capture(backend);
        EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 2u);
        ExpectSurface(stage, image, first, atFirst, GpuLight::kUp, GpuLight::kUp, rough);
        ExpectSurface(stage, image, second, atSecond, GpuLight::kUp, GpuLight::kUp, metal);
        backend.WaitIdle();
    }

    // ---- The HDR path ----

    inline constexpr float kBrightSun = 20.0f;
    /// A light that a half float target cannot hold: an infinity there unless a shader keeps the value finite
    inline constexpr float kBeyondHalf = 1.0e6f;

    /// The largest colour channel of a pixel, 0 for one the image does not have
    inline int Brightest(const PixelBuffer& image, uint32_t x, uint32_t y) {
        const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
        if (x >= image.width || y >= image.height || offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << x << ", " << y << ")";
            return 0;
        }
        return std::max({image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2]});
    }

    /// The peak of a mirror-smooth metal under a bright sun is above the largest half float: it shows white through the tonemap, and neither
    /// it nor the bloom turns anything black
    inline void ExpectASharpHighlightAboveTheHalfRangeToStayWhite(IRenderer& backend) {
        ASSERT_TRUE(GpuHdr::DrawsIntoFloatTargets(backend));
        GpuLight::Stage stage(backend);
        const GpuLight::Sample peak = GpuLight::SampleAt(stage.scene.camera, kMirror, GpuLight::kUp);
        const GpuLight::Sample aside = GpuLight::SampleAt(stage.scene.camera, Vec3{-2.4f, 0.0f, 0.0f}, GpuLight::kUp);
        stage.scene.light.direction = SunToMirrorAt(stage.scene.camera.position, peak.point, GpuLight::kUp);
        stage.scene.light.intensity = kBrightSun;
        stage.scene.post.tonemap = Tonemap::Aces;
        stage.AddQuad({0.0f, 0.0f}, {5.0f, 4.0f}, MakeMaterial(1.0f, 0.0f));

        for (const float strength : {0.0f, 1.0f}) {
            SCOPED_TRACE(::testing::Message() << "bloom " << strength);
            stage.scene.post.bloom.strength = strength;
            const PixelBuffer image = stage.Capture(backend);
            ExpectPixel(image, peak.x, peak.y, Color{255, 255, 255, 255});
            EXPECT_GT(Brightest(image, aside.x, aside.y), kPixelTolerance);
        }
    }

    /// An emissive far above the half range, and two Add billboards that each come near it and pass it together: the writers hold their own
    /// colour, and only the readers of the picture can hold the sum
    inline void ExpectWhatPassesTheHalfRangeToStayWhiteUnderBloom(IRenderer& backend) {
        ASSERT_TRUE(GpuHdr::DrawsIntoFloatTargets(backend));
        GpuLight::Stage stage(backend);
        stage.scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
        stage.scene.light.intensity = kBeyondHalf;
        stage.scene.ambient.intensity = 0.0f;
        stage.scene.post.tonemap = Tonemap::Aces;
        stage.scene.post.bloom.strength = 1.0f;
        const Vec3 atEmissive{-2.4f, 0.0f, 0.0f};
        const Vec3 atAdded{2.4f, 0.0f, 0.0f};
        Material glowing = MakeMaterial(0.0f, 1.0f, Vec3{kBeyondHalf, kBeyondHalf, kBeyondHalf});
        stage.AddQuad({atEmissive.x, atEmissive.y}, {1.0f, 1.0f}, glowing);
        const Array<Billboard, 2> layers{Billboard{.position = atAdded, .size = Vec2{2.0f, 2.0f}}, Billboard{.position = atAdded, .size = Vec2{2.0f, 2.0f}}};
        stage.scene.billboardGroups.push_back(BillboardGroup{.billboards = {layers.data(), layers.size()}, .blend = BlendMode::Add, .lit = true});

        const PixelBuffer image = stage.Capture(backend);
        const GpuLight::Sample emissive = GpuLight::SampleAt(stage.scene.camera, atEmissive, GpuLight::kUp);
        const GpuLight::Sample added = GpuLight::SampleAt(stage.scene.camera, atAdded, GpuLight::kUp);
        ExpectPixel(image, emissive.x, emissive.y, Color{255, 255, 255, 255});
        ExpectPixel(image, added.x, added.y, Color{255, 255, 255, 255});
    }

    /// A quad scaled by 0 along its normal has a zero normal: it shows the ambient light the model gives one, and its neighbour and the bloom
    /// stay as they are
    inline void ExpectAFlattenedMeshToShowTheAmbientLight(IRenderer& backend) {
        ASSERT_TRUE(GpuHdr::DrawsIntoFloatTargets(backend));
        GpuLight::Stage stage(backend);
        LightWithTheSun(stage.scene);
        stage.scene.ambient.intensity = 0.5f;
        const Material material = MakeMaterial(0.0f, kRoughness);
        const Vec3 atFlat{-1.5f, 0.0f, 0.0f};
        const Vec3 atWhole{1.5f, 0.0f, 0.0f};
        stage.scene.instances.push_back(MeshInstance{stage.quad.Get(), material, Mat4::Translation(atFlat) * Mat4::Scale(Vec3{1.0f, 1.0f, 0.0f})});
        stage.AddQuad({atWhole.x, atWhole.y}, {1.0f, 1.0f}, material);

        ASSERT_TRUE(Differ(Expected(stage, material, atFlat, Vec3{}), Expected(stage, material, atFlat)));
        const PixelBuffer straight = stage.Capture(backend);
        ExpectSurface(stage, straight, material, atFlat, Vec3{});
        ExpectSurface(stage, straight, material, atWhole);

        stage.scene.post.tonemap = Tonemap::Aces;
        stage.scene.post.bloom.strength = 1.0f;
        const PixelBuffer toned = stage.Capture(backend);
        for (const Vec3& at : {atFlat, atWhole}) {
            const GpuLight::Sample sample = GpuLight::SampleAt(stage.scene.camera, at, GpuLight::kUp);
            EXPECT_GT(Brightest(toned, sample.x, sample.y), kPixelTolerance) << "at x " << at.x;
        }
    }

}  // namespace BECore::Tests::GpuPbr
