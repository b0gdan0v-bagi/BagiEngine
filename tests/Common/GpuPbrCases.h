#pragma once

// The pictures of the metallic-roughness model under Renderer3D on a GPU backend. The tests of the backends call them, so they expect the same
// pixels of each: every case takes a started backend with a back buffer of GpuPbr::kWidth x kHeight. The expected colour is worked out by
// `PbrShading.h`, the CPU form of the model, from the scene's own light, camera and material.

#include <BECore/Renderer/Render3D/PbrShading.h>
#include <Common/GpuLightCases.h>

namespace BECore::Tests::GpuPbr {

    inline constexpr uint32_t kWidth = GpuLight::kWidth;
    inline constexpr uint32_t kHeight = GpuLight::kHeight;

    /// Whether the shaders of the build draw the specular terms of the model. The expectations take them from `PbrShading.h` only then, and
    /// are the diffuse of the model alone before
    inline constexpr bool kSpecularDrawn = false;

    inline const Color kTint{200, 150, 90, 255};
    inline constexpr float kSun = 0.7f;
    inline constexpr float kRoughness = 0.6f;

    inline Vec3 Product(const Vec3& a, const Vec3& b) {
        return {a.x * b.x, a.y * b.y, a.z * b.z};
    }

    /// What one light of radiance 1 gives
    inline Vec3 LightResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer, const Vec3& toLight) {
        return kSpecularDrawn ? PbrLightResponse(surface, normal, toViewer, toLight) : PbrDiffuseColor(surface) * LambertTerm(normal, toLight);
    }

    /// What the ambient light of radiance 1 gives
    inline Vec3 AmbientResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer) {
        return kSpecularDrawn ? PbrAmbientResponse(surface, normal, toViewer) : PbrDiffuseColor(surface);
    }

    inline Vec3 Radiance(const Color& color, float intensity) {
        return ColorToLinear(color).XYZ() * intensity;
    }

    inline Color ToColor(const Vec3& linear) {
        return {LinearToSrgb(linear.x), LinearToSrgb(linear.y), LinearToSrgb(linear.z), 255};
    }

    /// The linear light that leaves a point of a quad of @p material under the sun and the ambient light of @p scene, seen by its camera. The
    /// quad is white under its tint, as a material without a texture is.
    inline Vec3 Leaving(const Scene3D& scene, const Material& material, const Vec3& normal, const Vec3& point) {
        const PbrSurface surface{.albedo = ColorToLinear(material.tint).XYZ(), .metallic = material.metallic, .roughness = material.roughness, .emissive = material.emissive};
        const Vec3 toViewer = (scene.camera.position - point).Normalized();
        const Vec3 toSun = -scene.light.direction.Normalized();
        return surface.emissive + Product(Radiance(scene.ambient.color, scene.ambient.intensity), AmbientResponse(surface, normal, toViewer)) +
               Product(Radiance(scene.light.color, scene.light.intensity), LightResponse(surface, normal, toViewer, toSun));
    }

    /// The colour the picture must show where the quad of @p material is seen at @p point of its plane
    inline Color Expected(const GpuLight::Stage& stage, const Material& material, const Vec3& point, const Vec3& normal = GpuLight::kUp) {
        const GpuLight::Sample sample = GpuLight::SampleAt(stage.scene.camera, point, GpuLight::kUp);
        return ToColor(Leaving(stage.scene, material, normal, sample.point));
    }

    inline void ExpectSurface(const GpuLight::Stage& stage, const PixelBuffer& image, const Material& material, const Vec3& point, const Vec3& normal = GpuLight::kUp) {
        const GpuLight::Sample sample = GpuLight::SampleAt(stage.scene.camera, point, GpuLight::kUp);
        SCOPED_TRACE(::testing::Message() << "at (" << point.x << ", " << point.y << ")");
        ExpectPixel(image, sample.x, sample.y, ToColor(Leaving(stage.scene, material, normal, sample.point)));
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
        EXPECT_TRUE(ColorsEqual(Expected(stage, plain, atPlain), Color{0, 0, 0, 255}));
    }

    /// A metal has no diffuse: under the sun it keeps what the model gives it besides, and a half metal takes half of its diffuse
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
        // The sun's diffuse is what the metal loses: it is the brightest quad under the sun and the darkest after
        ASSERT_GT(Expected(stage, dielectric, atDielectric).r, Expected(stage, half, atHalf).r);
        ASSERT_GT(Expected(stage, half, atHalf).r, Expected(stage, metal, atMetal).r);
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
        ASSERT_FALSE(ColorsEqual(Expected(stage, matte, atMatte), Expected(stage, shiny, atShiny)));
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

        ASSERT_FALSE(ColorsEqual(Expected(stage, factors, atPlain), Expected(stage, MakeMaterial(0.0f, 1.0f), atPlain)));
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

}  // namespace BECore::Tests::GpuPbr
