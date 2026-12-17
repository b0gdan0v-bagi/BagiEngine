#include "EnvironmentBake.h"

#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr double kPiD = std::numbers::pi;
        constexpr float kHalf = 0.5f;

        /// The shaders never read the alpha of a texel; 1 keeps a viewer of the texture from showing it transparent
        constexpr float kOpaqueAlpha = 1.0f;

        /// The filtered sampling reads a pyramid level that is one finer than the sample's solid angle says (Krivanek and Colbert): it
        /// trades a little noise for no blur beyond the lobe
        constexpr float kLodBias = 1.0f;

        /// The tangent frame of a normal takes +X as its helper this close to the poles, where +Y is nearly parallel to the normal
        constexpr float kPoleLimit = 0.999f;

        /// A solid angle grows with the square of a texel's side, and the pyramid halves the side: a level is half the log2 of the area ratio
        constexpr float kLevelsPerAreaOctave = 0.5f;

        /// Per band of `ShBasis`: the cosine-lobe factor over pi (pi, 2 pi / 3 and pi / 4, each over pi), so a coefficient is in the contract's units
        constexpr Array<double, 3> kBandScale{1.0, 2.0 / 3.0, 1.0 / 4.0};

        [[nodiscard]] size_t BandOf(size_t coefficient) {
            return coefficient == 0 ? 0 : (coefficient < 4 ? 1 : 2);
        }

        /// A radiance the half-float texture can hold: NaN and negative are 0, infinity and a sun beyond the finite range the largest half
        [[nodiscard]] float CleanChannel(float value) {
            return value > 0.0f ? std::min(value, kHalfMax) : 0.0f;
        }

        [[nodiscard]] Vec3 CleanRadiance(const Vec3& radiance) {
            return {CleanChannel(radiance.x), CleanChannel(radiance.y), CleanChannel(radiance.z)};
        }

        [[nodiscard]] uint64_t TexelCount(uint32_t width, uint32_t height) {
            return static_cast<uint64_t>(width) * height;
        }

        /// The source cells that destination cell @p dst covers when @p srcSize cells are resampled to @p dstSize, with the share of the
        /// destination cell each one is: a box filter of any ratio, exact in area
        void ForEachCovered(uint32_t srcSize, uint32_t dstSize, uint32_t dst, FunctionRef<void(uint32_t, double)> visit) {
            const double scale = static_cast<double>(srcSize) / dstSize;
            const double begin = dst * scale;
            const double end = begin + scale;
            const uint32_t first = static_cast<uint32_t>(std::floor(begin));
            const uint32_t last = std::min(srcSize - 1, static_cast<uint32_t>(std::ceil(end)) - 1);
            for (uint32_t i = first; i <= last; ++i) {
                const double overlap = std::min(end, i + 1.0) - std::max(begin, static_cast<double>(i));
                if (overlap > 0.0) {
                    visit(i, overlap / scale);
                }
            }
        }

        /// The image resampled by a box filter to @p width x @p height (each channel cleaned on the way in)
        [[nodiscard]] EnvironmentSource ResampleBox(const EnvironmentSource& source, uint32_t width, uint32_t height) {
            EnvironmentSource wide{width, source.height, {}};
            wide.texels.resize(TexelCount(width, source.height));
            for (uint32_t y = 0; y < source.height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    Vec3 sum;
                    ForEachCovered(source.width, width, x,
                                   [&](uint32_t i, double weight) { sum = sum + CleanRadiance(source.texels[static_cast<size_t>(y) * source.width + i]) * static_cast<float>(weight); });
                    wide.texels[static_cast<size_t>(y) * width + x] = sum;
                }
            }
            EnvironmentSource result{width, height, {}};
            result.texels.resize(TexelCount(width, height));
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    Vec3 sum;
                    ForEachCovered(source.height, height, y, [&](uint32_t i, double weight) { sum = sum + wide.texels[static_cast<size_t>(i) * width + x] * static_cast<float>(weight); });
                    result.texels[static_cast<size_t>(y) * width + x] = sum;
                }
            }
            return result;
        }

        /// A bilinear read of the image at `uv` (0..1, row 0 up), texel centres at half texels. A sky is continuous across the seam at u 0 / 1,
        /// so the equirect reads wrap horizontally; a cube face and the poles clamp
        [[nodiscard]] Vec3 SampleBilinear(const EnvironmentSource& image, float u, float v, bool wrapHorizontally) {
            const float x = u * static_cast<float>(image.width) - kHalf;
            const float y = v * static_cast<float>(image.height) - kHalf;
            const float floorX = std::floor(x);
            const float floorY = std::floor(y);
            const float fractionX = x - floorX;
            const float fractionY = y - floorY;
            const int64_t width = image.width;
            const int64_t height = image.height;
            const auto column = [&](int64_t i) { return wrapHorizontally ? ((i % width) + width) % width : std::clamp<int64_t>(i, 0, width - 1); };
            const auto row = [&](int64_t j) { return std::clamp<int64_t>(j, 0, height - 1); };
            const int64_t x0 = column(static_cast<int64_t>(floorX));
            const int64_t x1 = column(static_cast<int64_t>(floorX) + 1);
            const int64_t y0 = row(static_cast<int64_t>(floorY));
            const int64_t y1 = row(static_cast<int64_t>(floorY) + 1);
            const auto at = [&](int64_t i, int64_t j) { return image.texels[static_cast<size_t>(j * width + i)]; };
            const Vec3 top = at(x0, y0) * (1.0f - fractionX) + at(x1, y0) * fractionX;
            const Vec3 bottom = at(x0, y1) * (1.0f - fractionX) + at(x1, y1) * fractionX;
            return top * (1.0f - fractionY) + bottom * fractionY;
        }

        /// A read between two levels of the pyramid, `lod` clamped to the levels there are
        [[nodiscard]] Vec3 SampleTrilinear(const Vector<EnvironmentSource>& pyramid, float u, float v, float lod) {
            const float top = static_cast<float>(pyramid.size() - 1);
            const float level = std::clamp(lod, 0.0f, top);
            const size_t finer = static_cast<size_t>(level);
            const float fraction = level - static_cast<float>(finer);
            const Vec3 fine = SampleBilinear(pyramid[finer], u, v, true);
            if (fraction <= 0.0f || finer + 1 >= pyramid.size()) {
                return fine;
            }
            return fine * (1.0f - fraction) + SampleBilinear(pyramid[finer + 1], u, v, true) * fraction;
        }

        /// Point @p index of @p count of the Hammersley set: the index over the count and the index's bits mirrored about the radix point
        [[nodiscard]] Vec2 Hammersley(uint32_t index, uint32_t count) {
            float mirrored = 0.0f;
            float digit = kHalf;
            for (uint32_t bits = index; bits != 0; bits >>= 1) {
                if ((bits & 1u) != 0) {
                    mirrored += digit;
                }
                digit *= kHalf;
            }
            return {static_cast<float>(index) / static_cast<float>(count), mirrored};
        }

        /// One sample of a GGX lobe about a normal that is also the view and the reflection, in the frame where that normal is +Z
        struct LobeSample {
            Vec3 local;    ///< the light direction
            float weight;  ///< `N.L`
            float lod;     ///< the pyramid level whose texels are as wide as the sample's share of the sphere
        };

        /// The importance samples of the lobe of @p roughness (alpha is its square, as `PbrShading.h`). Their directions and levels do not
        /// depend on the normal, so one set serves every texel of a level. @p baseTexelSolidAngle is the solid angle of a texel of the
        /// pyramid's base
        [[nodiscard]] Vector<LobeSample> MakeLobe(float roughness, float baseTexelSolidAngle) {
            const float alpha = roughness * roughness;
            const float alphaSquared = alpha * alpha;
            Vector<LobeSample> lobe;
            lobe.reserve(kBakeLobeSamples);
            for (uint32_t i = 0; i < kBakeLobeSamples; ++i) {
                const Vec2 point = Hammersley(i, kBakeLobeSamples);
                const float azimuth = 2.0f * kPi * point.x;
                const float cosHalf = std::sqrt((1.0f - point.y) / (1.0f + (alphaSquared - 1.0f) * point.y));
                const float sinHalf = std::sqrt(std::max(0.0f, 1.0f - cosHalf * cosHalf));
                // With the view equal to the normal, `V.H` is `N.H`, and the light is the view mirrored about the half vector
                const Vec3 light{2.0f * cosHalf * sinHalf * std::cos(azimuth), 2.0f * cosHalf * sinHalf * std::sin(azimuth), 2.0f * cosHalf * cosHalf - 1.0f};
                if (light.z <= 0.0f) {
                    continue;
                }
                const float denominator = cosHalf * cosHalf * (alphaSquared - 1.0f) + 1.0f;
                const float distribution = alphaSquared / (kPi * denominator * denominator);
                // The density of the light direction is `D * N.H / (4 V.H)`, which is D / 4 here; a sample stands for 1 / (count * density)
                const float sampleSolidAngle = 4.0f / (static_cast<float>(kBakeLobeSamples) * distribution);
                const float lod = std::max(0.0f, kLevelsPerAreaOctave * std::log2(sampleSolidAngle / baseTexelSolidAngle) + kLodBias);
                lobe.push_back({light, light.z, lod});
            }
            return lobe;
        }

        /// The radiance a lobe about @p normal sees, by the samples of @p lobe over the pyramid
        [[nodiscard]] Vec3 FilterLobe(const Vector<EnvironmentSource>& pyramid, const Vector<LobeSample>& lobe, const Vec3& normal) {
            const Vec3 helper = std::abs(normal.y) < kPoleLimit ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
            const Vec3 tangent = Cross(helper, normal).Normalized();
            const Vec3 bitangent = Cross(normal, tangent);
            Vec3 sum;
            float weightSum = 0.0f;
            for (const LobeSample& sample : lobe) {
                const Vec3 direction = tangent * sample.local.x + bitangent * sample.local.y + normal * sample.local.z;
                const Vec2 uv = EquirectUv(direction);
                sum = sum + SampleTrilinear(pyramid, uv.x, uv.y, sample.lod) * sample.weight;
                weightSum += sample.weight;
            }
            return weightSum > 0.0f ? sum / weightSum : Vec3{};
        }

        void AppendTexel(Vector<uint16_t>& texels, const Vec3& radiance) {
            texels.push_back(FloatToHalf(radiance.x));
            texels.push_back(FloatToHalf(radiance.y));
            texels.push_back(FloatToHalf(radiance.z));
            texels.push_back(FloatToHalf(kOpaqueAlpha));
        }

        /// The nine coefficients of the contract from an image: the projection of its radiance on `ShBasis`, each texel weighted by its
        /// exact solid angle (the sphere's 4 pi in all), each band times its cosine-lobe factor over pi
        [[nodiscard]] Array<Vec3, kShCoefficients> ProjectIrradiance(const EnvironmentSource& image) {
            Array<Array<double, 3>, kShCoefficients> sums{};
            const double rowHeight = kPiD / image.height;
            const double columnWidth = 2.0 * kPiD / image.width;
            for (uint32_t y = 0; y < image.height; ++y) {
                const double top = kPiD / 2.0 - y * rowHeight;
                const double solidAngle = columnWidth * (std::sin(top) - std::sin(top - rowHeight));
                for (uint32_t x = 0; x < image.width; ++x) {
                    const Vec3 direction = EquirectDirection({(x + kHalf) / static_cast<float>(image.width), (y + kHalf) / static_cast<float>(image.height)});
                    const Array<float, kShCoefficients> basis = ShBasis(direction);
                    const Vec3& radiance = image.texels[static_cast<size_t>(y) * image.width + x];
                    for (size_t i = 0; i < kShCoefficients; ++i) {
                        const double weight = basis[i] * solidAngle;
                        sums[i][0] += radiance.x * weight;
                        sums[i][1] += radiance.y * weight;
                        sums[i][2] += radiance.z * weight;
                    }
                }
            }
            Array<Vec3, kShCoefficients> coefficients{};
            for (size_t i = 0; i < kShCoefficients; ++i) {
                const double scale = kBandScale[BandOf(i)];
                coefficients[i] = {static_cast<float>(sums[i][0] * scale), static_cast<float>(sums[i][1] * scale), static_cast<float>(sums[i][2] * scale)};
            }
            return coefficients;
        }

        /// Where a direction meets a cube map (the OpenGL face table): the face in the order of `kCubeFaceCount` and the point of it, 0..1
        struct CubeLookup {
            size_t face = 0;
            float s = 0.0f;
            float t = 0.0f;
        };

        [[nodiscard]] CubeLookup LookUpCube(const Vec3& d) {
            const float ax = std::abs(d.x);
            const float ay = std::abs(d.y);
            const float az = std::abs(d.z);
            size_t face = 0;
            float sc = 0.0f;
            float tc = 0.0f;
            float major = 0.0f;
            if (ax >= ay && ax >= az) {
                face = d.x > 0.0f ? 0 : 1;
                sc = d.x > 0.0f ? -d.z : d.z;
                tc = -d.y;
                major = ax;
            } else if (ay >= az) {
                face = d.y > 0.0f ? 2 : 3;
                sc = d.x;
                tc = d.y > 0.0f ? d.z : -d.z;
                major = ay;
            } else {
                face = d.z > 0.0f ? 4 : 5;
                sc = d.z > 0.0f ? d.x : -d.x;
                tc = -d.y;
                major = az;
            }
            return {face, kHalf * (sc / major + 1.0f), kHalf * (tc / major + 1.0f)};
        }

    }  // namespace

    std::expected<EnvironmentSource, String> EnvironmentSourceFromCube(Span<const EnvironmentSource, kCubeFaceCount> faces) {
        const uint32_t side = faces[0].width;
        if (side < kBakeMinHeight) {
            return std::unexpected(Format("the cube face is {} x {}: a face must be at least {} on a side", faces[0].width, faces[0].height, kBakeMinHeight));
        }
        for (size_t i = 0; i < kCubeFaceCount; ++i) {
            const EnvironmentSource& face = faces[i];
            if (face.width != side || face.height != side) {
                return std::unexpected(Format("cube face {} is {} x {}, the first is {} x {}: the faces must be squares of one size", i, face.width, face.height, side, side));
            }
            if (face.texels.size() != TexelCount(side, side)) {
                return std::unexpected(Format("cube face {} holds {} texels, {} x {} need {}", i, face.texels.size(), side, side, TexelCount(side, side)));
            }
        }
        const uint32_t width = static_cast<uint32_t>(std::min<uint64_t>(2ull * side, kEnvironmentMaxWidth));
        EnvironmentSource result{width, width / 2, {}};
        result.texels.resize(TexelCount(result.width, result.height));
        for (uint32_t y = 0; y < result.height; ++y) {
            for (uint32_t x = 0; x < result.width; ++x) {
                const Vec3 direction = EquirectDirection({(x + kHalf) / static_cast<float>(result.width), (y + kHalf) / static_cast<float>(result.height)});
                const CubeLookup lookup = LookUpCube(direction);
                result.texels[static_cast<size_t>(y) * result.width + x] = CleanRadiance(SampleBilinear(faces[lookup.face], lookup.s, lookup.t, false));
            }
        }
        return result;
    }

    std::expected<EnvironmentData, String> BakeEnvironment(const EnvironmentSource& source, const BakeOptions& options) {
        if (source.height < kBakeMinHeight || static_cast<uint64_t>(source.width) != 2ull * source.height) {
            return std::unexpected(Format("the source is {} x {}: the width must be twice the height, which is at least {}", source.width, source.height, kBakeMinHeight));
        }
        if (source.texels.size() != TexelCount(source.width, source.height)) {
            return std::unexpected(Format("the source holds {} texels, {} x {} need {}", source.texels.size(), source.width, source.height, TexelCount(source.width, source.height)));
        }
        if (options.maxWidth % 2 != 0 || options.maxWidth < 2 * kBakeMinHeight || options.maxWidth > kEnvironmentMaxWidth) {
            return std::unexpected(Format("the maximum width {} is out of range: an even number from {} to {}", options.maxWidth, 2 * kBakeMinHeight, kEnvironmentMaxWidth));
        }
        const uint32_t width = std::min(source.width, options.maxWidth);
        const uint32_t height = width / 2;
        const uint32_t levelLimit = std::min(HdrImageMaxLevels(width, height), kEnvironmentMaxLevels);
        if (options.levels == 0 || options.levels > levelLimit) {
            return std::unexpected(Format("{} levels asked of a {} x {} environment: 1 to {} are possible", options.levels, width, height, levelLimit));
        }

        // The pyramid the lobe filter reads: level 0 is the sky as the texture will have it, each next one halves
        Vector<EnvironmentSource> pyramid;
        pyramid.push_back(ResampleBox(source, width, height));
        for (uint32_t level = 1; level < HdrImageMaxLevels(width, height); ++level) {
            pyramid.push_back(ResampleBox(pyramid.back(), HdrImageLevelSide(width, level), HdrImageLevelSide(height, level)));
        }

        EnvironmentData data;
        data.width = width;
        data.height = height;
        data.levelCount = options.levels;
        data.texels.reserve(HdrImageTexelCount(width, height, options.levels) * kHdrImageComponents);
        for (const Vec3& radiance : pyramid[0].texels) {
            AppendTexel(data.texels, radiance);
        }
        const float baseTexelSolidAngle = 4.0f * kPi / static_cast<float>(TexelCount(width, height));
        for (uint32_t level = 1; level < options.levels; ++level) {
            const float roughness = static_cast<float>(level) / static_cast<float>(options.levels - 1);
            const Vector<LobeSample> lobe = MakeLobe(roughness, baseTexelSolidAngle);
            const uint32_t levelWidth = HdrImageLevelSide(width, level);
            const uint32_t levelHeight = HdrImageLevelSide(height, level);
            for (uint32_t y = 0; y < levelHeight; ++y) {
                for (uint32_t x = 0; x < levelWidth; ++x) {
                    const Vec3 normal = EquirectDirection({(x + kHalf) / static_cast<float>(levelWidth), (y + kHalf) / static_cast<float>(levelHeight)});
                    AppendTexel(data.texels, FilterLobe(pyramid, lobe, normal));
                }
            }
        }

        const uint32_t irradianceWidth = std::min(width, kBakeIrradianceWidth);
        data.irradiance = ProjectIrradiance(ResampleBox(pyramid[0], irradianceWidth, irradianceWidth / 2));
        return data;
    }

}  // namespace BECore
