#pragma once

// The cases of the half-float texture, of the environment light, of a blend of two skies, of the sky and of the fog on a GPU backend. The tests of the GPU backends call them, so
// they expect the same pixels of each. The texture case takes a back buffer of GpuPass::kWidth x kHeight, the others one of kSceneWidth x
// kSceneHeight. The environment is made by BakeEnvironment from a small sky, so the bake, the texture layout and the shader are checked
// together, against the CPU reference of EnvironmentShading.h.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/Environment/EnvironmentBake.h>
#include <BECore/Renderer/Environment/EnvironmentPair.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuHdrCases.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuPbrCases.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests::GpuEnvironment {

    using GpuPass::Encode;
    using GpuPass::kBackground;
    using GpuPass::kHeight;
    using GpuPass::kWidth;

    // The picture of the case of the half-float texture: two levels, level 1 half the width and height
    inline constexpr uint32_t kHdrWidth = 4;
    inline constexpr uint32_t kHdrHeight = 2;
    inline constexpr uint32_t kHdrLevels = 2;
    inline constexpr float kHdrLevelOneValue = 0.25f;
    // Where it is drawn: 1:1, so a sample is the centre of a texel and level 0 is the one the sampler takes
    inline constexpr float kHdrX = 8.0f;
    inline constexpr float kHdrY = 8.0f;
    // A tint of a light grey: its linear value is 0.125 within a byte's rounding, so the largest texel, 8.0, reaches 1.0 and a clamped upload gives 0.125
    inline const Color kHdrTint{99, 99, 99, 255};

    /// The value of a channel of the texel at @p index: distinct across the eight texels, one above 1, each of them a whole number of eighths
    /// so that a half float holds it exactly
    inline float HdrChannelValue(uint32_t index) {
        constexpr Array<float, 8> kValues{0.0f, 0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
        return kValues[index % kValues.size()];
    }

    /// The half floats of the two levels, in the layout of HdrImage: level 0 row by row from the top, then level 1. Red, green and blue
    /// follow the texel index at other offsets, so a swapped channel or a turned row shows
    inline Vector<uint16_t> MakeHdrTexels() {
        Vector<uint16_t> texels;
        for (uint32_t texel = 0; texel < kHdrWidth * kHdrHeight; ++texel) {
            texels.push_back(FloatToHalf(HdrChannelValue(texel)));
            texels.push_back(FloatToHalf(HdrChannelValue(texel + 3)));
            texels.push_back(FloatToHalf(HdrChannelValue(texel + 5)));
            texels.push_back(FloatToHalf(1.0f));
        }
        for (uint32_t texel = 0; texel < HdrImageLevelSide(kHdrWidth, 1) * HdrImageLevelSide(kHdrHeight, 1); ++texel) {
            texels.insert(texels.end(), {FloatToHalf(kHdrLevelOneValue), FloatToHalf(kHdrLevelOneValue), FloatToHalf(kHdrLevelOneValue), FloatToHalf(1.0f)});
        }
        return texels;
    }

    /// What a texel channel of @p value makes of the tinted draw in the 8-bit output: the sampler hands the shader the value as it is, the tint
    /// multiplies it in linear light and the target encodes it
    inline uint8_t ExpectedHdrChannel(float value) {
        return Encode(value * SrgbToLinear(kHdrTint.r));
    }

    /**
     * An RGBA16F texture keeps what it was given: a value above 1 (8.0 would show as 0.125 if the upload clamped it), the row order, the
     * channels and the levels, and the renderer counts its bytes. The pixels are those of a 1:1 draw of level 0 with a tint, since the output
     * is 8-bit: the texel times the tint, encoded.
     */
    inline void ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(IRenderer& backend) {
        const Vector<uint16_t> texels = MakeHdrTexels();
        const HdrImage image{kHdrWidth, kHdrHeight, kHdrLevels, texels};
        ASSERT_TRUE(ValidateHdrImage(image).has_value());

        backend.TakeRenderCounters();
        const IntrusivePtr<ITexture> texture = backend.CreateHdrTexture(image);
        ASSERT_TRUE(texture);
        EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
        EXPECT_EQ(texture->GetPath(), TexturePaths::memory);
        EXPECT_EQ(texture->GetWidth(), static_cast<float>(kHdrWidth));
        EXPECT_EQ(texture->GetHeight(), static_cast<float>(kHdrHeight));
        EXPECT_EQ(texture->GetMipLevelCount(), kHdrLevels);
        EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, texels.size() * sizeof(uint16_t));

        const PixelBuffer frame =
            CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(*texture, nullptr, kHdrX, kHdrY, static_cast<float>(kHdrWidth), static_cast<float>(kHdrHeight), kHdrTint); });
        for (uint32_t row = 0; row < kHdrHeight; ++row) {
            for (uint32_t column = 0; column < kHdrWidth; ++column) {
                SCOPED_TRACE(::testing::Message() << "texel " << column << ", " << row);
                const uint32_t texel = row * kHdrWidth + column;
                ExpectPixel(frame, static_cast<uint32_t>(kHdrX) + column, static_cast<uint32_t>(kHdrY) + row,
                            {ExpectedHdrChannel(HdrChannelValue(texel)), ExpectedHdrChannel(HdrChannelValue(texel + 3)), ExpectedHdrChannel(HdrChannelValue(texel + 5)), 255});
            }
        }
        ExpectPixel(frame, 2, 2, kBackground);
        backend.WaitIdle();  // before the texture goes
    }

    /// A picture that cannot be a texture makes none, and the renderer is left as it was
    inline void ExpectABadHdrImageToBeRefused(IRenderer& backend) {
        const Vector<uint16_t> texels = MakeHdrTexels();
        backend.TakeRenderCounters();
        EXPECT_FALSE(backend.CreateHdrTexture({kHdrWidth, kHdrHeight, kHdrLevels, Span<const uint16_t>(texels.data(), texels.size() - 1)}));
        EXPECT_FALSE(backend.CreateHdrTexture({kHdrWidth, kHdrHeight, 0, texels}));
        EXPECT_FALSE(backend.CreateHdrTexture({0, kHdrHeight, 1, texels}));
        EXPECT_FALSE(backend.CreateHdrTexture({kHdrWidth, kHdrHeight, 4, texels}));
        EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, 0u);
    }

    // ---- The environment light and the fog of Renderer3D ----

    inline constexpr uint32_t kSceneWidth = GpuPbr::kWidth;
    inline constexpr uint32_t kSceneHeight = GpuPbr::kHeight;

    // The sky: the upper half bright blue, the lower half dim orange, a bright disc on the horizon at +X (u 0.75), four levels. Its values are
    // chosen so that the surfaces of the cases stay under the output's top
    inline constexpr uint32_t kSkyWidth = 64;
    inline constexpr uint32_t kSkyHeight = 32;
    inline constexpr uint32_t kSkyLevels = 4;
    inline constexpr float kDiscRadius = 4.0f;  // in texels of level 0
    inline const Vec3 kSkyAbove{0.20f, 0.35f, 0.60f};
    inline const Vec3 kSkyBelow{0.30f, 0.15f, 0.05f};
    inline const Vec3 kSkyDisc{8.0f, 6.0f, 4.0f};

    struct SkyColors {
        Vec3 above;
        Vec3 below;
        Vec3 disc;
    };
    inline const SkyColors kDayColors{kSkyAbove, kSkyBelow, kSkyDisc};
    // The second sky of a blend: each half and the disc far from the first's, so that a share of one in the other shows
    inline const SkyColors kDuskColors{{0.50f, 0.10f, 0.25f}, {0.05f, 0.35f, 0.40f}, {2.0f, 7.0f, 8.0f}};
    // A mirror shows the disc at full strength, so its cases take a smaller share of it
    inline constexpr float kSpecularIntensity = 0.12f;
    inline constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
    inline const Color kWhite{255, 255, 255, 255};
    inline const Vec3 kFloorUp{0.0f, 1.0f, 0.0f};

    inline EnvironmentSource MakeSkySource(bool withDisc, const SkyColors& colors = kDayColors) {
        EnvironmentSource source{kSkyWidth, kSkyHeight, {}};
        for (uint32_t y = 0; y < kSkyHeight; ++y) {
            for (uint32_t x = 0; x < kSkyWidth; ++x) {
                const float fromDiscX = static_cast<float>(x) + 0.5f - 0.75f * static_cast<float>(kSkyWidth);
                const float fromDiscY = static_cast<float>(y) + 0.5f - 0.5f * static_cast<float>(kSkyHeight);
                const bool inDisc = withDisc && fromDiscX * fromDiscX + fromDiscY * fromDiscY < kDiscRadius * kDiscRadius;
                source.texels.push_back(inDisc ? colors.disc : (y < kSkyHeight / 2 ? colors.above : colors.below));
            }
        }
        return source;
    }

    /// The baked sky, as a texture of the backend and as numbers: the CPU reads the levels the way the sampler does (bilinear inside a level,
    /// wrapping in x and clamped in y, linear between two levels), so a case judges the pixels without a tolerance wider than the sampler's own
    struct Sky {
        explicit Sky(IRenderer& backend, bool withDisc = true) : Sky(backend, MakeSkySource(withDisc)) {}

        Sky(IRenderer& backend, const EnvironmentSource& source) {
            std::expected<EnvironmentData, String> baked = BakeEnvironment(source, BakeOptions{kSkyWidth, kSkyLevels});
            if (!baked) {
                ADD_FAILURE() << "the bake failed: " << baked.error().c_str();
                return;
            }
            data = std::move(*baked);
            texture = backend.CreateHdrTexture(data.AsHdrImage());
            EXPECT_TRUE(texture);
        }

        [[nodiscard]] Environment3D Describe(float intensity, float yawRadians = 0.0f) const {
            Environment3D environment;
            environment.specular = texture;
            environment.irradiance = data.irradiance;
            environment.levelCount = data.levelCount;
            environment.intensity = intensity;
            environment.yawRadians = yawRadians;
            return environment;
        }

        [[nodiscard]] Vec3 Texel(uint32_t level, int x, int y) const {
            size_t first = 0;
            for (uint32_t before = 0; before < level; ++before) {
                first += static_cast<size_t>(HdrImageLevelSide(data.width, before)) * HdrImageLevelSide(data.height, before);
            }
            const auto width = static_cast<int>(HdrImageLevelSide(data.width, level));
            const auto height = static_cast<int>(HdrImageLevelSide(data.height, level));
            const int column = (x % width + width) % width;
            const size_t index = first + static_cast<size_t>(std::clamp(y, 0, height - 1) * width + column);
            const uint16_t* texel = data.texels.data() + index * 4;
            return {HalfToFloat(texel[0]), HalfToFloat(texel[1]), HalfToFloat(texel[2])};
        }

        [[nodiscard]] Vec3 Bilinear(uint32_t level, const Vec2& uv) const {
            const float x = uv.x * static_cast<float>(HdrImageLevelSide(data.width, level)) - 0.5f;
            const float y = uv.y * static_cast<float>(HdrImageLevelSide(data.height, level)) - 0.5f;
            const float left = std::floor(x);
            const float top = std::floor(y);
            const float shareX = x - left;
            const float shareY = y - top;
            const auto ix = static_cast<int>(left);
            const auto iy = static_cast<int>(top);
            const Vec3 upper = Texel(level, ix, iy) * (1.0f - shareX) + Texel(level, ix + 1, iy) * shareX;
            const Vec3 lower = Texel(level, ix, iy + 1) * (1.0f - shareX) + Texel(level, ix + 1, iy + 1) * shareX;
            return upper * (1.0f - shareY) + lower * shareY;
        }

        /// The irradiance the lit shaders are given
        [[nodiscard]] Array<Vec3, kShCoefficients> Irradiance() const {
            Array<Vec3, kShCoefficients> coefficients = data.irradiance;
            if (other != nullptr) {
                for (size_t i = 0; i < kShCoefficients; ++i) {
                    coefficients[i] = Lerp(data.irradiance[i], other->data.irradiance[i], share);
                }
            }
            return coefficients;
        }

        /// What the shader reads for a direction already turned by the yaw
        [[nodiscard]] Vec3 Prefiltered(const Vec3& direction, float roughness) const {
            const Vec3 own = OwnPrefiltered(direction, roughness);
            return other == nullptr ? own : Lerp(own, other->OwnPrefiltered(direction, roughness), share);
        }

        /// This sky alone: the level the roughness names, the two neighbours blended
        [[nodiscard]] Vec3 OwnPrefiltered(const Vec3& direction, float roughness) const {
            const float top = static_cast<float>(data.levelCount - 1);
            const float lod = EnvironmentLod(roughness, top);
            const float lower = std::floor(lod);
            const float share = lod - lower;
            const Vec2 uv = EquirectUv(direction);
            const Vec3 near = Bilinear(static_cast<uint32_t>(lower), uv);
            if (share <= 0.0f) {
                return near;
            }
            const Vec3 far = Bilinear(static_cast<uint32_t>(lower) + 1, uv);
            return near * (1.0f - share) + far * share;
        }

        EnvironmentData data;
        IntrusivePtr<ITexture> texture;
        // Set on the reference of a blend: what is read mixes this sky with `other` by `share`, each from its own numbers, so that a wrong
        // layout of the pair texture cannot hide in the reference
        const Sky* other = nullptr;
        float share = 0.0f;
    };

    /// The two skies of the blend cases and the one texture of both
    struct SkyBlend {
        explicit SkyBlend(IRenderer& backend) : first(backend), second(backend, MakeSkySource(true, kDuskColors)) {
            const std::expected<EnvironmentPair, String> pair = MakeEnvironmentPair(first.data, second.data);
            if (!pair) {
                ADD_FAILURE() << "no pair: " << pair.error().c_str();
                return;
            }
            texture = backend.CreateHdrTexture(pair->AsHdrImage());
            EXPECT_TRUE(texture);
        }

        [[nodiscard]] Environment3D Describe(float weight, float intensity, float yawRadians = 0.0f) const {
            Environment3D environment = first.Describe(intensity, yawRadians);
            environment.specular = texture;
            environment.blend = EnvironmentBlend3D{second.data.irradiance, weight};
            return environment;
        }

        /// The sky whose numbers are what the picture at @p weight shows
        [[nodiscard]] Sky Reference(float weight) const {
            Sky mixed = first;
            mixed.other = &second;
            mixed.share = weight;
            return mixed;
        }

        Sky first;
        Sky second;
        IntrusivePtr<ITexture> texture;
    };

    inline Material MakeSurface(const Color& tint, float metallic, float roughness) {
        Material material;
        material.tint = tint;
        material.metallic = metallic;
        material.roughness = roughness;
        return material;
    }

    /// A quad in the plane y = 0 moved to @p center, of half sizes @p half along x and z, facing up or down
    inline void AddPlane(GpuLight::Stage& stage, const Vec3& center, const Vec2& half, bool facingUp, const Material& material) {
        const float turn = facingUp ? -kQuarterTurn : kQuarterTurn;
        stage.scene.instances.push_back(MeshInstance{stage.quad.Get(), material, Mat4::Translation(center) * Mat4::RotationX(turn) * Mat4::Scale(Vec3{half.x, half.y, 1.0f})});
    }

    inline void Look(Scene3D& scene, const Vec3& from, const Vec3& to) {
        scene.camera.position = from;
        scene.camera.target = to;
    }

    /// The linear light that the scene's fog leaves of @p color at @p point
    inline Vec3 Fogged(const Scene3D& scene, const Vec3& color, const Vec3& point) {
        const Fog3D& fog = scene.fog;
        if (fog.density <= 0.0f) {
            return color;
        }
        const Vec3 camera = scene.camera.position;
        const float depth = FogOpticalDepth(fog.density, fog.heightFalloff, fog.baseHeight, camera.y, point.y, (point - camera).Length(), fog.startDistance);
        return FogApply(color, ColorToLinear(fog.color).XYZ(), depth);
    }

    /// The linear light that leaves @p point of a surface of @p material with the unit normal @p normal: the environment of the scene (the
    /// flat ambient light without one), the sun with the share of its shadow, the lamps and the emission, then the fog. @p sky is the
    /// scene's environment's texture, as numbers.
    inline Vec3 Leaving(const Scene3D& scene, const Sky* sky, const Material& material, const Vec3& normal, const Vec3& point, float sunShare = 1.0f, const GpuPbr::MapTexels& texels = {}) {
        if (!scene.environment || sky == nullptr) {
            return Fogged(scene, GpuPbr::Leaving(scene, material, normal, point, sunShare, texels), point);
        }
        // The emission, the sun and the lamps are the flat model's: it with no ambient light
        Scene3D without;
        without.camera = scene.camera;
        without.light = scene.light;
        without.localLights = scene.localLights;
        without.ambient.intensity = 0.0f;
        const Vec3 rest = GpuPbr::Leaving(without, material, normal, point, sunShare, texels);

        const Vec2 metallicRoughness = PbrMetallicRoughness(material.metallic, material.roughness, GpuPbr::DataTexel(texels.metallicRoughness));
        const PbrSurface surface{.albedo = ColorToLinear(material.tint).XYZ(), .metallic = metallicRoughness.x, .roughness = metallicRoughness.y};
        const float occlusion = PbrOcclusion(material.occlusionStrength, GpuPbr::DataTexel(texels.occlusion).x);
        const Vec3 toViewer = (scene.camera.position - point).Normalized();
        // The sky turns by the yaw, so the directions it is asked for turn the other way
        const float cosine = std::cos(scene.environment->yawRadians);
        const float sine = -std::sin(scene.environment->yawRadians);
        const Vec3 irradiance = EnvironmentIrradiance(sky->Irradiance(), RotateAboutY(normal, cosine, sine));
        const Vec3 prefiltered = sky->Prefiltered(RotateAboutY(ReflectionVector(normal, toViewer), cosine, sine), metallicRoughness.y);
        const Vec3 total = rest + PbrEnvironmentResponse(surface, normal, toViewer, irradiance, prefiltered, occlusion) * scene.environment->intensity;
        return Fogged(scene, total, point);
    }

    /// The colour the picture shows where the plane through @p point with the unit normal @p normal is seen by the camera
    inline Color Expected(const GpuLight::Stage& stage, const Sky* sky, const Material& material, const Vec3& point, const Vec3& normal = kFloorUp, float sunShare = 1.0f,
                          const GpuPbr::MapTexels& texels = {}) {
        const GpuLight::Sample sample = GpuPbr::SampleOn(stage.scene.camera, point, normal);
        return GpuPbr::ToColor(Leaving(stage.scene, sky, material, normal, sample.point, sunShare, texels));
    }

    inline void ExpectOn(const GpuLight::Stage& stage, const Sky* sky, const PixelBuffer& image, const Material& material, const Vec3& point, const Vec3& normal = kFloorUp, float sunShare = 1.0f,
                         const GpuPbr::MapTexels& texels = {}) {
        const GpuLight::Sample sample = GpuPbr::SampleOn(stage.scene.camera, point, normal);
        SCOPED_TRACE(::testing::Message() << "at (" << point.x << ", " << point.y << ", " << point.z << ")");
        ExpectPixel(image, sample.x, sample.y, GpuPbr::ToColor(Leaving(stage.scene, sky, material, normal, sample.point, sunShare, texels)));
    }

    inline Color PixelAt(const PixelBuffer& image, uint32_t x, uint32_t y) {
        const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
        if (offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << x << ", " << y << ")";
            return {};
        }
        return {image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2], image.rgba[offset + 3]};
    }

    /// The camera over the plane y = 0 at @p height (negative: under it), looking down at its middle
    inline void ViewTheFloorFrom(Scene3D& scene, float height) {
        Look(scene, Vec3{0.0f, height, 4.0f}, Vec3{});
    }

    /// An up-facing floor lit by the environment alone shows the irradiance of up, times the intensity; one facing down the sky below. Half
    /// the intensity halves it, and without an environment the flat ambient light of the scene is the light again.
    inline void ExpectASurfaceToTakeTheIrradianceOfItsNormalTimesTheIntensity(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        stage.scene.ambient.intensity = 0.5f;  // the flat ambient light, which an environment replaces
        const Material matte = MakeSurface(kWhite, 0.0f, 1.0f);
        AddPlane(stage, Vec3{}, {6.0f, 6.0f}, true, matte);
        ViewTheFloorFrom(stage.scene, 5.0f);
        const Array<Vec3, 3> points{Vec3{-2.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 0.0f}, Vec3{2.0f, 0.0f, -1.0f}};
        const auto judge = [&] {
            const PixelBuffer image = stage.Capture(backend);
            for (const Vec3& point : points) {
                ExpectOn(stage, &sky, image, matte, point);
            }
        };

        stage.scene.environment = sky.Describe(1.0f);
        const Color full = Expected(stage, &sky, matte, points[1]);
        ASSERT_GT(full.b, full.r) << "the sky above is blue";
        judge();

        stage.scene.environment = sky.Describe(0.5f);
        ASSERT_TRUE(GpuPbr::Differ(full, Expected(stage, &sky, matte, points[1])));
        judge();

        stage.scene.environment.reset();
        ASSERT_TRUE(GpuPbr::Differ(full, Expected(stage, &sky, matte, points[1])));
        judge();

        // From below, a plane that faces down sees the orange half
        stage.scene.environment = sky.Describe(1.0f);
        stage.scene.instances.clear();
        AddPlane(stage, Vec3{}, {6.0f, 6.0f}, false, matte);
        ViewTheFloorFrom(stage.scene, -5.0f);
        const Vec3 normal{0.0f, -1.0f, 0.0f};
        const Color below = Expected(stage, &sky, matte, points[1], normal);
        ASSERT_GT(below.r, below.b) << "the sky below is orange";
        const PixelBuffer image = stage.Capture(backend);
        for (const Vec3& point : points) {
            ExpectOn(stage, &sky, image, matte, point, normal);
        }
        backend.WaitIdle();  // before the sky goes
    }

    /// A mirror at a slant shows the level its reflection names: the disc itself at roughness 0, a blur of it at 1, and the two levels
    /// around the lod between
    inline void ExpectASmoothMetalToReflectTheSkyAndARoughOneTheBlurredLevel(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        stage.scene.environment = sky.Describe(kSpecularIntensity);
        // The reflection of the viewer about the floor looks at the disc, a few degrees over the horizon at +X
        Look(stage.scene, Vec3{-8.0f, 1.0f, 0.0f}, Vec3{});
        AddPlane(stage, Vec3{}, {6.0f, 6.0f}, true, MakeSurface(Color{235, 235, 235, 255}, 1.0f, 0.0f));
        const Array<Vec3, 4> points{Vec3{-1.0f, 0.0f, 0.0f}, Vec3{0.5f, 0.0f, 0.0f}, Vec3{2.0f, 0.0f, 0.0f}, Vec3{0.5f, 0.0f, 1.0f}};

        Array<Color, 3> shown;
        const Array<float, 3> roughnesses{0.0f, 0.5f, 1.0f};
        for (size_t i = 0; i < roughnesses.size(); ++i) {
            SCOPED_TRACE(::testing::Message() << "roughness " << roughnesses[i]);
            Material& metal = stage.scene.instances[0].material;
            metal.roughness = roughnesses[i];
            shown[i] = Expected(stage, &sky, metal, points[1]);
            const PixelBuffer image = stage.Capture(backend);
            for (const Vec3& point : points) {
                ExpectOn(stage, &sky, image, metal, point);
            }
        }
        EXPECT_TRUE(GpuPbr::Differ(shown[0], shown[1])) << "the case cannot tell the lod between two levels from level 0";
        EXPECT_TRUE(GpuPbr::Differ(shown[1], shown[2])) << "the case cannot tell the lod between two levels from the blurred level";
        EXPECT_GT(shown[0].r, shown[2].r + 6 * kPixelTolerance);
        backend.WaitIdle();
    }

    /// The yaw turns the sky: a viewer and a sky both turned a quarter see the same picture, which also pins the direction of the turn. A sky
    /// that is the same in every azimuth gives the same diffuse light to a surface facing up whatever the yaw.
    inline void ExpectTheYawToTurnTheSkyAndNotTheDiffuseLightOfAnEvenSky(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        const Material metal = MakeSurface(Color{235, 235, 235, 255}, 1.0f, 0.0f);
        AddPlane(stage, Vec3{}, {6.0f, 6.0f}, true, metal);
        const Vec3 viewer{-8.0f, 1.0f, 0.0f};
        const Vec3 turnedViewer = RotateAboutY(viewer, 0.0f, 1.0f);  // a quarter turn that takes +X toward -Z, as the yaw does
        const Array<Vec3, 3> points{Vec3{-1.0f, 0.0f, 0.0f}, Vec3{0.5f, 0.0f, 0.0f}, Vec3{2.0f, 0.0f, 0.5f}};

        stage.scene.environment = sky.Describe(kSpecularIntensity);
        Look(stage.scene, viewer, Vec3{});
        const PixelBuffer unturned = stage.Capture(backend);
        for (const Vec3& point : points) {
            ExpectOn(stage, &sky, unturned, metal, point);
        }

        // The viewer is where the turn took it, and the sky has turned with it: the same picture
        Look(stage.scene, turnedViewer, Vec3{});
        const Color atTheDisc = Expected(stage, &sky, metal, RotateAboutY(points[1], 0.0f, 1.0f));
        stage.scene.environment = sky.Describe(kSpecularIntensity, kQuarterTurn);
        ASSERT_TRUE(GpuPbr::Differ(atTheDisc, Expected(stage, &sky, metal, RotateAboutY(points[1], 0.0f, 1.0f)))) << "the case cannot tell a turned sky from one that stays";
        const PixelBuffer turned = stage.Capture(backend);
        for (const Vec3& point : points) {
            const Vec3 moved = RotateAboutY(point, 0.0f, 1.0f);
            ExpectOn(stage, &sky, turned, metal, moved);
            const GpuLight::Sample before = GpuPbr::SampleOn(stage.scene.camera, moved, kFloorUp);
            ExpectPixel(turned, before.x, before.y, PixelAt(unturned, before.x, before.y));
        }

        // A sky without the disc is the same in every azimuth: the diffuse light of up does not move with the yaw
        const Sky even(backend, false);
        ASSERT_TRUE(even.texture);
        const Material matte = MakeSurface(kWhite, 0.0f, 1.0f);
        stage.scene.instances.clear();
        AddPlane(stage, Vec3{}, {6.0f, 6.0f}, true, matte);
        ViewTheFloorFrom(stage.scene, 5.0f);
        Optional<Color> first;
        for (const float yaw : {0.0f, kQuarterTurn, 1.0f}) {
            SCOPED_TRACE(::testing::Message() << "yaw " << yaw);
            stage.scene.environment = even.Describe(1.0f, yaw);
            const PixelBuffer image = stage.Capture(backend);
            ExpectOn(stage, &even, image, matte, points[1]);
            const GpuLight::Sample sample = GpuPbr::SampleOn(stage.scene.camera, points[1], kFloorUp);
            if (first) {
                ExpectPixel(image, sample.x, sample.y, *first);
            } else {
                first = PixelAt(image, sample.x, sample.y);
            }
        }
        backend.WaitIdle();
    }

    /// An occlusion map of 0 takes the environment's diffuse and specular light and keeps the emission, a strength of one half takes half of
    /// it; the surface shader reads the environment behind its five other textures
    inline void ExpectAnOcclusionMapToDimTheEnvironmentAndKeepTheEmission(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        stage.scene.environment = sky.Describe(1.0f);
        ViewTheFloorFrom(stage.scene, 5.0f);
        Material open = MakeSurface(kWhite, 0.0f, 0.8f);
        open.emissive = Vec3{0.1f, 0.05f, 0.0f};
        Material occluded = open;
        occluded.occlusionMap = GpuPbr::MakeFlat(backend, Color{0, 255, 255, 255}, true);
        ASSERT_TRUE(occluded.occlusionMap);
        Material half = occluded;
        half.occlusionStrength = 0.5f;
        const GpuPbr::MapTexels dark{.occlusion = Color{0, 255, 255, 255}};
        const Vec3 atOpen{-2.5f, 0.0f, 0.0f};
        const Vec3 atOccluded{0.0f, 0.0f, 0.0f};
        const Vec3 atHalf{2.5f, 0.0f, 0.0f};
        AddPlane(stage, atOpen, {1.0f, 2.0f}, true, open);
        AddPlane(stage, atOccluded, {1.0f, 2.0f}, true, occluded);
        AddPlane(stage, atHalf, {1.0f, 2.0f}, true, half);

        const Color emissionAlone = GpuPbr::ToColor(open.emissive);
        ASSERT_TRUE(GpuPbr::Differ(Expected(stage, &sky, open, atOpen), emissionAlone));
        ASSERT_FALSE(GpuPbr::Differ(Expected(stage, &sky, occluded, atOccluded, kFloorUp, 1.0f, dark), emissionAlone));
        ASSERT_TRUE(GpuPbr::Differ(Expected(stage, &sky, half, atHalf, kFloorUp, 1.0f, dark), Expected(stage, &sky, open, atOpen)));
        const PixelBuffer image = stage.Capture(backend);
        ExpectOn(stage, &sky, image, open, atOpen);
        ExpectOn(stage, &sky, image, occluded, atOccluded, kFloorUp, 1.0f, dark);
        ExpectOn(stage, &sky, image, half, atHalf, kFloorUp, 1.0f, dark);
        backend.WaitIdle();
    }

    /// A quad of the shader that has the shadow map and every map at once, in the plane z = 0 of the Stage, with the quad's caster in front of
    /// its left part and a skinned copy on the right
    struct ShadowedScene {
        ShadowedScene(IRenderer& backend, const Sky& sky) : stage(backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            EXPECT_NE(device, nullptr);
            stage.scene.light.direction = Vec3{-1.0f, 0.0f, -1.0f};
            stage.scene.light.intensity = GpuPbr::kSun;
            stage.scene.ambient.intensity = 0.3f;  // the flat ambient light, which the environment replaces
            stage.scene.environment = sky.Describe(0.6f);

            mapped = GpuPbr::MakeMaterial(1.0f, 1.0f, Vec3{0.2f, 0.2f, 0.2f});
            mapped.metallicRoughnessMap = GpuPbr::MakeFlat(backend, texels.metallicRoughness, true);
            mapped.occlusionMap = GpuPbr::MakeFlat(backend, texels.occlusion, true);
            mapped.emissiveMap = GpuPbr::MakeFlat(backend, texels.emissive, false);
            EXPECT_TRUE(mapped.metallicRoughnessMap && mapped.occlusionMap && mapped.emissiveMap);
            // The caster's shadow lies at the floor's x = -2.4, away from the point that is judged lit
            stage.AddQuad({floorCenter.x, floorCenter.y}, {2.2f, 3.0f}, mapped);
            stage.scene.instances.push_back(MeshInstance{stage.quad.Get(), Material{}, Mat4::Translation(Vec3{-0.4f, 0.0f, 2.0f}) * Mat4::Scale(Vec3{0.6f, 0.6f, 1.0f})});

            GpuPass::SkinnedQuads quads;
            quads.Add({0.0f, 0.0f}, {1.0f, 1.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
            skinned = Mesh::CreateSkinned(*device, {quads.vertices.data(), quads.vertices.size()}, {quads.indices.data(), quads.indices.size()}, "skinned"_intern);
            EXPECT_TRUE(skinned);
            pose = {Mat4::Translation(atSkinned)};
            stage.scene.instances.push_back(MeshInstance{skinned.Get(), mapped, Mat4::Identity(), {pose.data(), pose.size()}});
        }

        GpuLight::Stage stage;
        const GpuPbr::MapTexels texels{.metallicRoughness = Color{77, 153, 204, 255}, .occlusion = Color{100, 0, 0, 255}, .emissive = Color{200, 120, 40, 255}};
        const Vec3 floorCenter{-2.3f, 0.0f, 0.0f};
        const Vec3 inShadow{-2.4f, 0.0f, 0.0f};
        const Vec3 inLight{-3.9f, 0.0f, 0.0f};
        const Vec3 atSkinned{2.5f, 0.0f, 0.0f};
        Material mapped;
        IntrusivePtr<Mesh> skinned;
        Array<Mat4, 1> pose;
    };

    /// The sun's shadow dims the sun alone and the environment stays, on the shadowed surface shader (seven textures: the base colour, the
    /// shadow map, the normal map, three maps and the environment) and on a skinned instance; no slot shifts the maps or the sky
    inline void ExpectTheSunsShadowToLeaveTheEnvironmentBesideTheShadowMapAndTheMaps(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        ShadowedScene scene(backend, sky);
        GpuLight::Stage& stage = scene.stage;
        const Vec3 normal = GpuLight::kUp;
        ASSERT_TRUE(GpuPbr::Differ(Expected(stage, &sky, scene.mapped, scene.inShadow, normal, 0.0f, scene.texels), Expected(stage, &sky, scene.mapped, scene.inShadow, normal, 1.0f, scene.texels)));
        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            const PixelBuffer image = stage.Capture(backend);
            ExpectOn(stage, &sky, image, scene.mapped, scene.inLight, normal, 1.0f, scene.texels);
            ExpectOn(stage, &sky, image, scene.mapped, scene.inShadow, normal, shadowed ? 0.0f : 1.0f, scene.texels);
            ExpectOn(stage, &sky, image, scene.mapped, scene.atSkinned, normal, 1.0f, scene.texels);
        }
        backend.WaitIdle();
    }

    /// A plain, a surface (a normal map that leaves the surface as it is) and a skinned instance in one frame, each lit by the environment, in an
    /// unshadowed and a shadowed form; the sun is off, so that the sky is all the light
    inline void ExpectPlainSurfaceAndSkinnedInstancesToBeLitByTheEnvironment(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        stage.scene.environment = sky.Describe(0.7f);
        Material factors = MakeSurface(Color{220, 200, 180, 255}, 0.6f, 0.3f);
        factors.emissive = Vec3{0.02f, 0.04f, 0.08f};

        const Vec3 atPlain{-2.5f, 0.0f, 0.0f};
        stage.AddQuad({atPlain.x, atPlain.y}, {1.0f, 1.0f}, factors);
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

        const Vec3 normal = GpuLight::kUp;
        stage.scene.environment->intensity = 0.0f;
        const Color dark = Expected(stage, &sky, factors, atPlain, normal);
        stage.scene.environment->intensity = 0.7f;
        ASSERT_TRUE(GpuPbr::Differ(dark, Expected(stage, &sky, factors, atPlain, normal)));
        for (const bool shadowed : {false, true}) {
            SCOPED_TRACE(shadowed ? "shadowed" : "unshadowed");
            stage.scene.light.shadow = shadowed ? Optional<DirectionalShadow>(DirectionalShadow{}) : std::nullopt;
            const PixelBuffer image = stage.Capture(backend);
            ExpectOn(stage, &sky, image, factors, atPlain, normal);
            ExpectOn(stage, &sky, image, mapped, atMapped, normal);
            ExpectOn(stage, &sky, image, factors, atSkinned, normal);
        }
        backend.WaitIdle();
    }

    // ---- The fog ----

    inline const Color kFogColor{150, 170, 200, 255};
    inline constexpr float kFogDensity = 0.05f;

    /// A large floor seen from a low camera that looks along it, so that its points lie at very different distances; the flat ambient light
    /// is all the light
    struct FogStage {
        explicit FogStage(IRenderer& backend, const Color& tint = Color{230, 200, 160, 255}) : stage(backend), material(MakeSurface(tint, 0.0f, 1.0f)) {
            stage.scene.ambient.intensity = 0.6f;
            Look(stage.scene, Vec3{0.0f, 2.0f, 6.0f}, Vec3{0.0f, 0.0f, -6.0f});
            AddPlane(stage, Vec3{}, {60.0f, 60.0f}, true, material);
            stage.scene.fog.color = kFogColor;
        }

        [[nodiscard]] Color Unfogged(const Vec3& point) {
            const Fog3D kept = stage.scene.fog;
            stage.scene.fog = Fog3D{};
            const Color unfogged = Expected(stage, nullptr, material, point);
            stage.scene.fog = kept;
            return unfogged;
        }

        GpuLight::Stage stage;
        Material material;
        // Near, in the middle and far, 6.3, 16 and 36 units from the camera
        Array<Vec3, 3> points{Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, -10.0f}, Vec3{0.0f, 0.0f, -30.0f}};
    };

    /// The fog fades a surface into its colour by the optical depth of the ray: more at a distance, none before the start distance, none
    /// with a density of 0
    inline void ExpectFogToFollowTheOpticalDepthAndTheStartDistance(IRenderer& backend) {
        FogStage fog(backend);
        Scene3D& scene = fog.stage.scene;
        const Vec3 fogLight = ColorToLinear(kFogColor).XYZ();
        const auto judge = [&] {
            const PixelBuffer image = fog.stage.Capture(backend);
            for (const Vec3& point : fog.points) {
                ExpectOn(fog.stage, nullptr, image, fog.material, point);
            }
        };

        judge();  // no fog: density 0
        scene.fog.density = kFogDensity;
        Array<Color, 3> shown;
        for (size_t i = 0; i < fog.points.size(); ++i) {
            shown[i] = Expected(fog.stage, nullptr, fog.material, fog.points[i]);
            ASSERT_TRUE(GpuPbr::Differ(shown[i], fog.Unfogged(fog.points[i]))) << "the case cannot tell fog from none at point " << i;
        }
        // Further away is nearer to the fog's colour
        const Color fogColor = GpuPbr::ToColor(fogLight);
        EXPECT_GT(GpuPbr::Distance(shown[0], fogColor), GpuPbr::Distance(shown[1], fogColor));
        EXPECT_GT(GpuPbr::Distance(shown[1], fogColor), GpuPbr::Distance(shown[2], fogColor));
        judge();

        // The near point lies before the start: its colour is the fog's absence; the others are fogged by the part of the ray after it
        scene.fog.startDistance = 10.0f;
        ASSERT_FALSE(GpuPbr::Differ(Expected(fog.stage, nullptr, fog.material, fog.points[0]), fog.Unfogged(fog.points[0])));
        ASSERT_TRUE(GpuPbr::Differ(Expected(fog.stage, nullptr, fog.material, fog.points[1]), shown[1]));
        judge();
    }

    /// The density falls with the height by the falloff from the base height: a camera over the base height and one under it see another
    /// fog of the same floor
    inline void ExpectHeightFogToFollowTheCameraAndTheBaseHeight(IRenderer& backend) {
        FogStage fog(backend);
        Scene3D& scene = fog.stage.scene;
        scene.fog.density = 0.02f;
        scene.fog.heightFalloff = 0.15f;
        Array<Color, 3> far;
        size_t index = 0;
        for (const float baseHeight : {-2.0f, 6.0f}) {  // the camera, 2 up, is over the first and under the second
            SCOPED_TRACE(::testing::Message() << "base height " << baseHeight);
            scene.fog.baseHeight = baseHeight;
            far[index++] = Expected(fog.stage, nullptr, fog.material, fog.points[2]);
            const PixelBuffer image = fog.stage.Capture(backend);
            for (const Vec3& point : fog.points) {
                ExpectOn(fog.stage, nullptr, image, fog.material, point);
            }
        }
        scene.fog.heightFalloff = 0.0f;
        far[index] = Expected(fog.stage, nullptr, fog.material, fog.points[2]);
        EXPECT_TRUE(GpuPbr::Differ(far[0], far[1]));
        EXPECT_TRUE(GpuPbr::Differ(far[0], far[2]));
        EXPECT_TRUE(GpuPbr::Differ(far[1], far[2]));
    }

    /// A translucent instance is fogged before it blends: its colour fades into the fog, its alpha is the tint's and the output shows the blend
    /// of the fogged colour over what was behind it
    inline void ExpectFogToLeaveTheAlphaOfATranslucentInstance(IRenderer& backend) {
        constexpr uint8_t kAlpha = 140;
        FogStage fog(backend, Color{230, 200, 160, kAlpha});
        Scene3D& scene = fog.stage.scene;
        scene.fog.density = kFogDensity;
        const float share = static_cast<float>(kAlpha) / 255.0f;
        const Vec3 behind = ColorToLinear(GpuShadow::kBackground).XYZ();
        const PixelBuffer image = fog.stage.Capture(backend);
        const Fog3D fogged = scene.fog;
        for (const Vec3& point : fog.points) {
            SCOPED_TRACE(::testing::Message() << "at (" << point.x << ", " << point.z << ")");
            const GpuLight::Sample sample = GpuPbr::SampleOn(scene.camera, point, kFloorUp);
            const Vec3 withFog = Leaving(scene, nullptr, fog.material, kFloorUp, sample.point);
            scene.fog = Fog3D{};
            const Vec3 withoutFog = Leaving(scene, nullptr, fog.material, kFloorUp, sample.point);
            scene.fog = fogged;
            const Color blended = GpuPbr::ToColor(withFog * share + behind * (1.0f - share));
            ExpectPixel(image, sample.x, sample.y, blended);
            // Fogged after the blend, or with the alpha of the fog, it would be another colour
            EXPECT_TRUE(GpuPbr::Differ(blended, GpuPbr::ToColor(Fogged(scene, withoutFog * share + behind * (1.0f - share), sample.point))));
        }
    }

    // ---- The sky ----

    /// The linear colour the sky shows at pixel (@p x, @p y): level 0 of the environment in the direction of the pixel's middle, turned by the
    /// yaw the way the lit shaders turn it, times the sky intensity. The direction is the camera's own ray (`Camera3D::MakeRay`), so a flipped
    /// row, a mirrored column or a wrong aspect of the shader shows
    inline Vec3 SkyAt(const Scene3D& scene, const Sky& sky, uint32_t x, uint32_t y) {
        const Vec3 direction = scene.camera.MakeRay(GpuPbr::PixelMiddle(x, y), GpuLight::kAspect).direction.Normalized();
        const Environment3D& environment = *scene.environment;
        const Vec3 looked = RotateAboutY(direction, std::cos(environment.yawRadians), -std::sin(environment.yawRadians));
        return sky.Prefiltered(looked, 0.0f) * environment.skyIntensity;
    }

    inline void ExpectTheSkyAt(const PixelBuffer& image, const Scene3D& scene, const Sky& sky, uint32_t x, uint32_t y) {
        SCOPED_TRACE(::testing::Message() << "sky at pixel (" << x << ", " << y << ")");
        ExpectPixel(image, x, y, GpuPbr::ToColor(SkyAt(scene, sky, x, y)));
    }

    /// A stage whose camera looks 60 degrees from -Z toward +X, level, so that the disc of the sky fills the right of the picture, the blue half
    /// is above the middle row, the orange half below and the left is plain sky. Its one quad lies outside the view: with nothing else in the
    /// picture the sky is all of it, and the pass still opens
    inline void ViewTheDisc(GpuLight::Stage& stage) {
        constexpr float kSixtyDegrees = std::numbers::pi_v<float> / 3.0f;
        Look(stage.scene, Vec3{0.0f, 0.0f, 8.0f}, Vec3{0.0f, 0.0f, 8.0f} + Vec3{std::sin(kSixtyDegrees), 0.0f, -std::cos(kSixtyDegrees)});
        stage.AddQuad({0.0f, 0.0f}, {1.0f, 1.0f});
    }

    /// Where the sky has the blue half, the orange half and the disc, as pixels of ViewTheDisc
    inline const Array<Vec2, 9> kDiscViewPixels{Vec2{16, 16}, Vec2{16, 176}, Vec2{128, 40}, Vec2{128, 150}, Vec2{40, 80}, Vec2{150, 110}, Vec2{200, 96}, Vec2{230, 96}, Vec2{200, 60}};

    /// The sky is the background: the pixels follow the direction of each, the blue half is up, the disc at +X is at the right, a sky intensity
    /// scales it and a scene that does not show it keeps the clear colour
    inline void ExpectTheSkyToShowTheEnvironmentAlongTheViewDirectionOfEachPixel(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        ViewTheDisc(stage);
        stage.scene.environment = sky.Describe(1.0f);

        const PixelBuffer image = stage.Capture(backend);
        const Color blue = GpuPbr::ToColor(SkyAt(stage.scene, sky, 16, 16));
        const Color orange = GpuPbr::ToColor(SkyAt(stage.scene, sky, 16, 176));
        const Color disc = GpuPbr::ToColor(SkyAt(stage.scene, sky, 230, 96));
        ASSERT_TRUE(GpuPbr::Differ(blue, orange));
        ASSERT_TRUE(GpuPbr::Differ(blue, disc));
        ASSERT_TRUE(GpuPbr::Differ(orange, disc));
        for (const Vec2& pixel : kDiscViewPixels) {
            ExpectTheSkyAt(image, stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
        }

        stage.scene.environment->skyIntensity = 0.5f;
        const PixelBuffer half = stage.Capture(backend);
        ASSERT_TRUE(GpuPbr::Differ(blue, GpuPbr::ToColor(SkyAt(stage.scene, sky, 16, 16))));
        for (const Vec2& pixel : kDiscViewPixels) {
            ExpectTheSkyAt(half, stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
        }

        stage.scene.environment->skyIntensity = 1.0f;
        stage.scene.environment->showSky = false;
        const PixelBuffer hidden = stage.Capture(backend);
        for (const Vec2& pixel : kDiscViewPixels) {
            ExpectPixel(hidden, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y), GpuShadow::kBackground);
        }
        backend.WaitIdle();
    }

    /// The yaw turns the sky the way it turns the light: a quarter turn brings the disc, which is at +X, to -Z, the middle of a camera that looks
    /// along it
    inline void ExpectTheYawToTurnTheSkyOfTheBackground(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        stage.AddQuad({0.0f, 0.0f}, {1.0f, 1.0f});  // in the middle of the view: the pixels below are above it, below it and aside
        // Over the quad the sky is the horizon and the disc's upper half when it is turned there
        const Array<Vec2, 5> pixels{Vec2{128, 8}, Vec2{128, 184}, Vec2{12, 30}, Vec2{244, 160}, Vec2{128, 60}};
        const Array<float, 3> yaws{0.0f, kQuarterTurn, -kQuarterTurn};
        Array<Color, 3> aheadAbove;
        for (size_t i = 0; i < yaws.size(); ++i) {
            SCOPED_TRACE(::testing::Message() << "yaw " << yaws[i]);
            stage.scene.environment = sky.Describe(1.0f, yaws[i]);
            aheadAbove[i] = GpuPbr::ToColor(SkyAt(stage.scene, sky, 128, 60));
            const PixelBuffer image = stage.Capture(backend);
            for (const Vec2& pixel : pixels) {
                ExpectTheSkyAt(image, stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
            }
        }
        EXPECT_TRUE(GpuPbr::Differ(aheadAbove[0], aheadAbove[1])) << "the case cannot tell a turned sky from one that stays";
        EXPECT_TRUE(GpuPbr::Differ(aheadAbove[1], aheadAbove[2])) << "the case cannot tell the two ways of turning apart";
        backend.WaitIdle();
    }

    /// A sky whose left half, up to u 0.5, has one colour and the right half another, so that its first and last columns differ
    inline EnvironmentSource MakeSeamSource() {
        EnvironmentSource source{kSkyWidth, kSkyHeight, {}};
        for (uint32_t y = 0; y < kSkyHeight; ++y) {
            for (uint32_t x = 0; x < kSkyWidth; ++x) {
                source.texels.push_back(x < kSkyWidth / 2 ? kSkyAbove : kSkyBelow);
            }
        }
        return source;
    }

    /// The first and the last column of the sky are neighbours at +Z: the background and a mirror that look there show their mix, not one
    /// of them
    inline void ExpectTheFirstAndTheLastColumnOfTheSkyToBlendAtTheSeam(IRenderer& backend) {
        const Sky sky(backend, MakeSeamSource());
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        // Toward +Z, with the quad behind the camera
        Look(stage.scene, Vec3{0.0f, 0.0f, 8.0f}, Vec3{0.0f, 0.0f, 9.0f});
        stage.AddQuad({0.0f, 0.0f}, {1.0f, 1.0f});
        stage.scene.environment = sky.Describe(1.0f);

        const Color atTheSeam = GpuPbr::ToColor(SkyAt(stage.scene, sky, 128, 96));
        ASSERT_TRUE(GpuPbr::Differ(atTheSeam, GpuPbr::ToColor(kSkyAbove))) << "the case cannot tell the mix from the first column";
        ASSERT_TRUE(GpuPbr::Differ(atTheSeam, GpuPbr::ToColor(kSkyBelow))) << "the case cannot tell the mix from the last column";
        const PixelBuffer image = stage.Capture(backend);
        for (const uint32_t x : {16u, 122u, 126u, 127u, 128u, 129u, 133u, 240u}) {
            ExpectTheSkyAt(image, stage.scene, sky, x, 96);
        }

        // A floor mirror seen from -Z reflects toward +Z
        const Material metal = MakeSurface(Color{235, 235, 235, 255}, 1.0f, 0.0f);
        stage.scene.instances.clear();
        AddPlane(stage, Vec3{}, {6.0f, 6.0f}, true, metal);
        stage.scene.environment = sky.Describe(kSpecularIntensity);
        Look(stage.scene, Vec3{0.0f, 1.0f, -8.0f}, Vec3{});
        const PixelBuffer mirror = stage.Capture(backend);
        for (const Vec3& point : {Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.1f, 0.0f, 0.0f}, Vec3{-0.1f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}}) {
            ExpectOn(stage, &sky, mirror, metal, point);
        }
        backend.WaitIdle();
    }

    /// Two quads in front of the sky of the stage's own camera, an opaque one on the left and a translucent one on the right
    struct SkyAndQuads {
        SkyAndQuads(IRenderer& backend, const Sky& sky) : stage(backend), matte(MakeSurface(kWhite, 0.0f, 1.0f)), glass(MakeSurface(Color{255, 255, 255, kGlassAlpha}, 0.0f, 1.0f)) {
            stage.scene.environment = sky.Describe(1.0f);
            stage.AddQuad({opaqueAt.x, opaqueAt.y}, {1.2f, 1.5f}, matte);
            stage.AddQuad({glassAt.x, glassAt.y}, {1.2f, 1.5f}, glass);
        }

        static constexpr uint8_t kGlassAlpha = 140;
        GpuLight::Stage stage;
        Material matte;
        Material glass;
        Vec2 opaqueAt{-2.3f, 0.0f};
        Vec2 glassAt{2.3f, 0.0f};
        // The sky beside the quads, above and below the horizon, and where each quad shows it
        Array<Vec2, 2> beside{Vec2{128, 10}, Vec2{128, 180}};
        Array<Vec3, 2> opaquePoints{Vec3{-2.3f, 0.8f, 0.0f}, Vec3{-2.3f, -0.8f, 0.0f}};
        Array<Vec3, 2> glassPoints{Vec3{2.3f, 0.8f, 0.0f}, Vec3{2.3f, -0.8f, 0.0f}};
    };

    /// An opaque instance covers the sky and shows as it does without one; a translucent one blends over the sky behind it, in linear light
    inline void ExpectInstancesToCoverOrBlendOverTheSky(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        SkyAndQuads scene(backend, sky);
        const PixelBuffer image = scene.stage.Capture(backend);
        for (const Vec2& pixel : scene.beside) {
            ExpectTheSkyAt(image, scene.stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
        }
        for (const Vec3& point : scene.opaquePoints) {
            ExpectOn(scene.stage, &sky, image, scene.matte, point, GpuLight::kUp);
        }
        const float share = static_cast<float>(SkyAndQuads::kGlassAlpha) / 255.0f;
        for (const Vec3& point : scene.glassPoints) {
            SCOPED_TRACE(::testing::Message() << "the translucent quad at (" << point.x << ", " << point.y << ")");
            const GpuLight::Sample sample = GpuPbr::SampleOn(scene.stage.scene.camera, point, GpuLight::kUp);
            const Vec3 surface = Leaving(scene.stage.scene, &sky, scene.glass, GpuLight::kUp, sample.point);
            const Vec3 behind = SkyAt(scene.stage.scene, sky, sample.x, sample.y);
            const Color blended = GpuPbr::ToColor(surface * share + behind * (1.0f - share));
            ExpectPixel(image, sample.x, sample.y, blended);
            EXPECT_TRUE(GpuPbr::Differ(blended, GpuPbr::ToColor(behind))) << "the case cannot tell the blend from the sky";
            EXPECT_TRUE(GpuPbr::Differ(blended, GpuPbr::ToColor(surface))) << "the case cannot tell the blend from the surface";
        }
        backend.WaitIdle();
    }

    /// The fog fades the instances and never the sky
    inline void ExpectTheSkyToStayUnfoggedWhereTheInstancesFade(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        SkyAndQuads scene(backend, sky);
        scene.stage.scene.fog.color = kFogColor;
        scene.stage.scene.fog.density = 5.0f;
        const PixelBuffer image = scene.stage.Capture(backend);
        for (const Vec2& pixel : scene.beside) {
            ExpectTheSkyAt(image, scene.stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
            ASSERT_TRUE(GpuPbr::Differ(GpuPbr::ToColor(SkyAt(scene.stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y))), GpuPbr::ToColor(ColorToLinear(kFogColor).XYZ())))
                << "the case cannot tell the sky from the fog";
        }
        for (const Vec3& point : scene.opaquePoints) {
            ExpectOn(scene.stage, &sky, image, scene.matte, point, GpuLight::kUp);
        }
        const Vec3 fogLight = ColorToLinear(kFogColor).XYZ();
        const GpuLight::Sample sample = GpuPbr::SampleOn(scene.stage.scene.camera, scene.opaquePoints[0], GpuLight::kUp);
        EXPECT_FALSE(GpuPbr::Differ(PixelAt(image, sample.x, sample.y), GpuPbr::ToColor(fogLight))) << "the instance is lost in the fog";
        backend.WaitIdle();
    }

    /// An environment that gives no light (an intensity of 0) still shows its sky, and the instance is lit by the flat ambient light
    inline void ExpectAnEnvironmentOfNoLightToShowItsSkyAndLeaveTheFlatAmbient(IRenderer& backend) {
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        SkyAndQuads scene(backend, sky);
        scene.stage.scene.environment->intensity = 0.0f;
        scene.stage.scene.ambient.intensity = 0.5f;
        const PixelBuffer image = scene.stage.Capture(backend);
        for (const Vec2& pixel : scene.beside) {
            ExpectTheSkyAt(image, scene.stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
        }
        Scene3D flat = scene.stage.scene;
        flat.environment.reset();
        for (const Vec3& point : scene.opaquePoints) {
            const GpuLight::Sample sample = GpuPbr::SampleOn(flat.camera, point, GpuLight::kUp);
            SCOPED_TRACE(::testing::Message() << "at (" << point.x << ", " << point.y << ")");
            ExpectPixel(image, sample.x, sample.y, GpuPbr::ToColor(Leaving(flat, nullptr, scene.matte, GpuLight::kUp, sample.point)));
        }
        backend.WaitIdle();
    }

    /// Through the tonemap chain the sky is part of the HDR picture: the pass is made for the float target and the tonemap sees the sky's
    /// linear light times the exposure
    inline void ExpectTheSkyToGoThroughTheTonemap(IRenderer& backend) {
        ASSERT_TRUE(GpuHdr::DrawsIntoFloatTargets(backend));
        const Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        GpuLight::Stage stage(backend);
        ViewTheDisc(stage);
        stage.scene.environment = sky.Describe(1.0f);
        stage.scene.post.tonemap = Tonemap::Aces;
        for (const float exposure : {1.0f, 0.5f}) {
            SCOPED_TRACE(::testing::Message() << "exposure " << exposure);
            stage.scene.post.exposure = exposure;
            const PixelBuffer image = stage.Capture(backend);
            for (const Vec2& pixel : kDiscViewPixels) {
                const auto x = static_cast<uint32_t>(pixel.x);
                const auto y = static_cast<uint32_t>(pixel.y);
                SCOPED_TRACE(::testing::Message() << "pixel (" << x << ", " << y << ")");
                ExpectPixel(image, x, y, GpuHdr::Encoded(GpuHdr::AcesFit(SkyAt(stage.scene, sky, x, y) * exposure)));
            }
            ASSERT_TRUE(GpuPbr::Differ(GpuHdr::Encoded(GpuHdr::AcesFit(SkyAt(stage.scene, sky, 16, 16) * exposure)), GpuPbr::ToColor(SkyAt(stage.scene, sky, 16, 16) * exposure)))
                << "the case cannot tell the tonemapped sky from the plain one";
        }
        backend.WaitIdle();
    }

    // ---- A blend of two skies ----

    // Small enough that the discs stay under the output's top, where the two would look alike
    inline constexpr float kBlendIntensity = 0.12f;

    /// Every channel of @p image is that of @p expected within the tolerance of a pixel
    inline void ExpectSamePicture(const PixelBuffer& image, const PixelBuffer& expected) {
        ASSERT_EQ(image.rgba.size(), expected.rgba.size());
        size_t differing = 0;
        for (size_t i = 0; i < image.rgba.size(); ++i) {
            differing += std::abs(static_cast<int>(image.rgba[i]) - static_cast<int>(expected.rgba[i])) > kPixelTolerance ? 1 : 0;
        }
        EXPECT_EQ(differing, 0u) << "channels differ between the two pictures";
    }

    /// Three surfaces side by side, seen at a slant with the sky above them: a matte one (the irradiance), a mirror that looks at the discs
    /// and a rough metal whose level lies between two
    struct BlendSurfaces {
        explicit BlendSurfaces(IRenderer& backend) : stage(backend) {
            const Color steel{235, 235, 235, 255};
            const Array<Material, 3> materials{MakeSurface(kWhite, 0.0f, 1.0f), MakeSurface(steel, 1.0f, 0.0f), MakeSurface(steel, 1.0f, 0.5f)};
            Look(stage.scene, Vec3{-8.0f, 1.0f, 0.0f}, Vec3{});
            for (size_t i = 0; i < points.size(); ++i) {
                AddPlane(stage, points[i], {3.0f, 1.2f}, true, materials[i]);
            }
        }

        void SetEnvironment(Environment3D environment) {
            environment.skyIntensity = kBlendIntensity;
            stage.scene.environment = std::move(environment);
        }

        /// What the picture of the scene shows at the three surfaces and at the pixels of the sky
        [[nodiscard]] Vector<Color> Colors(const Sky& sky) const {
            Vector<Color> colors;
            for (size_t i = 0; i < points.size(); ++i) {
                colors.push_back(Expected(stage, &sky, stage.scene.instances[i].material, points[i]));
            }
            for (const Vec2& pixel : skyPixels) {
                colors.push_back(GpuPbr::ToColor(SkyAt(stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y))));
            }
            return colors;
        }

        void ExpectPictureOf(const PixelBuffer& image, const Sky& sky) const {
            for (size_t i = 0; i < points.size(); ++i) {
                ExpectOn(stage, &sky, image, stage.scene.instances[i].material, points[i]);
            }
            for (const Vec2& pixel : skyPixels) {
                ExpectTheSkyAt(image, stage.scene, sky, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
            }
        }

        GpuLight::Stage stage;
        Array<Vec3, 3> points{Vec3{0.0f, 0.0f, -2.5f}, Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 2.5f}};
        // The disc is ahead, just over the horizon; the others are plain sky
        Array<Vec2, 3> skyPixels{Vec2{128, 64}, Vec2{20, 30}, Vec2{230, 40}};
    };

    /// At weight 0 the picture is that of the first sky alone, at 1 that of the second alone, at one half the mix of the two: the diffuse
    /// light, the mirrored and the blurred reflection and the background
    inline void ExpectABlendToBeTheFirstSkyAtZeroTheSecondAtOneAndTheirMixBetween(IRenderer& backend) {
        const SkyBlend skies(backend);
        ASSERT_TRUE(skies.texture);
        BlendSurfaces scene(backend);
        scene.SetEnvironment(skies.Describe(0.0f, kBlendIntensity));

        const Vector<Color> first = scene.Colors(skies.Reference(0.0f));
        const Vector<Color> half = scene.Colors(skies.Reference(0.5f));
        const Vector<Color> second = scene.Colors(skies.Reference(1.0f));
        for (size_t i = 0; i < first.size(); ++i) {
            ASSERT_TRUE(GpuPbr::Differ(first[i], half[i])) << "place " << i << " cannot tell the first sky from the mix";
            ASSERT_TRUE(GpuPbr::Differ(half[i], second[i])) << "place " << i << " cannot tell the mix from the second sky";
        }

        for (const float weight : {0.0f, 0.5f, 1.0f}) {
            SCOPED_TRACE(::testing::Message() << "weight " << weight);
            scene.SetEnvironment(skies.Describe(weight, kBlendIntensity));
            const PixelBuffer image = scene.stage.Capture(backend);
            scene.ExpectPictureOf(image, skies.Reference(weight));
            if (weight != 0.5f) {
                scene.SetEnvironment((weight == 0.0f ? skies.first : skies.second).Describe(kBlendIntensity));
                ExpectSamePicture(image, scene.stage.Capture(backend));
            }
        }
        backend.WaitIdle();  // before the skies go
    }

    /// Straight up and straight down, where each sky ends at an edge it may share with the other in the pair texture: the background, a mirror
    /// and the most blurred level show the sky of the weight and no colour of the other
    inline void ExpectNoSkyOfABlendToBleedIntoTheOtherAtThePoles(IRenderer& backend) {
        const SkyBlend skies(backend);
        ASSERT_TRUE(skies.texture);
        const Array<Vec2, 3> pixels{Vec2{128, 96}, Vec2{127, 95}, Vec2{150, 80}};
        for (const float height : {2.0f, -2.0f}) {
            // Looking down at a mirror the sky straight up is reflected; looking up at it, the one straight down
            SCOPED_TRACE(height > 0.0f ? "from above" : "from below");
            GpuLight::Stage stage(backend);
            Look(stage.scene, Vec3{0.0f, height, 0.0f}, Vec3{});
            stage.scene.camera.up = Vec3{1.0f, 0.0f, 0.0f};  // the view is vertical
            const Vec3 normal{0.0f, height > 0.0f ? 1.0f : -1.0f, 0.0f};
            AddPlane(stage, Vec3{}, {6.0f, 6.0f}, height > 0.0f, MakeSurface(Color{235, 235, 235, 255}, 1.0f, 0.0f));

            for (const float weight : {0.0f, 0.5f, 1.0f}) {
                SCOPED_TRACE(::testing::Message() << "weight " << weight);
                const Sky reference = skies.Reference(weight);
                const auto judge = [&](FunctionRef<void(const PixelBuffer&)> expect) {
                    stage.scene.environment = skies.Describe(weight, kBlendIntensity);
                    stage.scene.environment->skyIntensity = kBlendIntensity;
                    const PixelBuffer image = stage.Capture(backend);
                    expect(image);
                    if (weight != 0.5f) {
                        stage.scene.environment = (weight == 0.0f ? skies.first : skies.second).Describe(kBlendIntensity);
                        stage.scene.environment->skyIntensity = kBlendIntensity;
                        ExpectSamePicture(image, stage.Capture(backend));
                    }
                };

                for (const float roughness : {0.0f, 1.0f}) {
                    SCOPED_TRACE(::testing::Message() << "roughness " << roughness);
                    Material& metal = stage.scene.instances[0].material;
                    metal.roughness = roughness;
                    judge([&](const PixelBuffer& image) { ExpectOn(stage, &reference, image, metal, Vec3{}, normal); });
                }

                // The background: the camera turns around, the plane is behind it
                const Vec3 viewer = stage.scene.camera.position;
                stage.scene.camera.target = viewer * 2.0f;
                judge([&](const PixelBuffer& image) {
                    for (const Vec2& pixel : pixels) {
                        ExpectTheSkyAt(image, stage.scene, reference, static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
                    }
                });
                stage.scene.camera.target = Vec3{};
            }
            backend.WaitIdle();  // before the stage goes
        }
    }

    /// One yaw turns both skies: the picture at the ends and in the middle of the blend is that of the turned skies
    inline void ExpectTheYawToTurnBothSkiesOfABlend(IRenderer& backend) {
        const SkyBlend skies(backend);
        ASSERT_TRUE(skies.texture);
        BlendSurfaces scene(backend);
        for (const float weight : {0.0f, 0.5f, 1.0f}) {
            SCOPED_TRACE(::testing::Message() << "weight " << weight);
            const Sky reference = skies.Reference(weight);
            scene.SetEnvironment(skies.Describe(weight, kBlendIntensity));
            const Vector<Color> unturned = scene.Colors(reference);

            scene.SetEnvironment(skies.Describe(weight, kBlendIntensity, kQuarterTurn));
            const Vector<Color> turned = scene.Colors(reference);
            // The mirror and the sky ahead showed the disc, which the turn takes away
            ASSERT_TRUE(GpuPbr::Differ(unturned[1], turned[1]));
            ASSERT_TRUE(GpuPbr::Differ(unturned[scene.points.size()], turned[scene.points.size()]));
            scene.ExpectPictureOf(scene.stage.Capture(backend), reference);
        }
        backend.WaitIdle();
    }

}  // namespace BECore::Tests::GpuEnvironment
