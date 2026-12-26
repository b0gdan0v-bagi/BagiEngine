#include "AssetMake.h"

#include <BECore/Audio/AudioDecode.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Random/Rng.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/Utils/AsciiText.h>
#include <CoreSDL/SDLScreenshot.h>
#include <EASTL/algorithm.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr StringView kPictureExtension = ".png";
        constexpr StringView kSoundExtension = ".wav";
        constexpr StringView kHeightMapExtension = ".r16";
        constexpr Color kDefaultColor{255, 255, 255, 255};

        /// Of the outer radius: the width of a ring and the radius of a star's inner corners
        constexpr float kRingWidth = 0.25f;
        constexpr float kStarInnerRadius = 0.45f;
        /// Of half the side: the radius of a rounded square's corners
        constexpr float kCornerRadius = 0.4f;
        constexpr size_t kStarCorners = 10;

        constexpr double kBeepPitch = 880.0;
        constexpr double kHitPitch = 160.0;
        constexpr double kCoinPitch = 988.0;
        constexpr double kBeepSeconds = 0.15;
        constexpr double kHitSeconds = 0.2;
        constexpr double kCoinSeconds = 0.4;

        /// Below full scale, so a sound that plays over others does not clip at once
        constexpr double kPeak = 0.7;
        /// The fades at the ends of a sound, without which it clicks
        constexpr double kAttackSeconds = 0.002;
        constexpr double kReleaseSeconds = 0.015;
        /// How far a hit's tone falls over its length, and how much of it is noise
        constexpr double kHitPitchFall = 0.6;
        constexpr double kHitNoise = 0.5;
        constexpr uint64_t kHitNoiseSeed = 1;
        /// Where a coin jumps to its second note, as a part of its length, and that note over the first (a fourth)
        constexpr double kCoinJump = 0.2;
        constexpr double kCoinStep = 4.0 / 3.0;

        std::unexpected<AssetImportError> Refuse(AssetImportCode code, String message) {
            return std::unexpected(AssetImportError{code, std::move(message)});
        }

        using AssetMakeKinds = EnumUtils<AssetMakeKind>;

        /// The kind as a request and a refusal write it
        String ShownKind(AssetMakeKind kind) {
            return AsciiText::ToLowerString(AssetMakeKinds::ToString(kind));
        }

        String KindNames() {
            String names;
            for (const AssetMakeKind kind : AssetMakeKinds::Values()) {
                if (!names.empty()) {
                    names += ", ";
                }
                names += ShownKind(kind);
            }
            return names;
        }

        std::expected<AssetMakeKind, AssetImportError> ReadKind(StringView text) {
            for (const AssetMakeKind kind : AssetMakeKinds::Values()) {
                if (AsciiText::EqualsIgnoreCase(AssetMakeKinds::ToString(kind), text)) {
                    return kind;
                }
            }
            return Refuse(AssetImportCode::InvalidParams, Format("'{}' is not a kind that is made: one of {}", ShownClientText(text), KindNames()));
        }

        /// The member of the request that the kind does not take, if one was given
        Optional<StringView> FindForeignMember(const AssetMakeRequest& request, AssetMakeKind kind) {
            if (kind == AssetMakeKind::HeightMap) {
                if (!request.color.empty()) {
                    return StringView("color");
                }
                if (!request.sprite.empty()) {
                    return StringView("sprite");
                }
            }
            if (IsSoundMake(kind)) {
                if (!request.color.empty()) {
                    return StringView("color");
                }
                if (request.size) {
                    return StringView("size");
                }
                return std::nullopt;
            }
            if (request.pitch) {
                return StringView("pitch");
            }
            if (request.seconds) {
                return StringView("seconds");
            }
            return std::nullopt;
        }

        std::expected<AssetImported, AssetImportError> MakeHeightMap(const FileSystem& fileSystem, const AssetMakeRequest& request, const AssetImportServices& services) {
            const int64_t side = request.size.value_or(kDefaultMakeSamples);
            // The range first: a number outside it must not be cut to a side that fits
            if (side < kMinHeightFieldSide || side > kMaxHeightFieldSide || !IsHeightFieldSide(static_cast<uint32_t>(side))) {
                return Refuse(AssetImportCode::InvalidParams,
                              Format("'size' of a height map is its samples a side, 2^m + 1 from {} to {} (such as {})", kMinHeightFieldSide, kMaxHeightFieldSide, kDefaultMakeSamples));
            }
            auto names = CheckAssetNames(AssetKind::HeightMap, request.folder, request.name, kHeightMapExtension, {}, services.library);
            if (!names) {
                return std::unexpected(std::move(names.error()));
            }
            auto plan = PlaceAsset(fileSystem, std::move(*names), services.library);
            if (!plan) {
                return std::unexpected(std::move(plan.error()));
            }
            auto flat = MakeFlatR16(static_cast<uint32_t>(side));
            if (!flat) {
                return Refuse(AssetImportCode::ImportFailed, Format("The height map could not be made: {}", flat.error()));
            }
            plan->bytes = std::move(*flat);
            plan->width = static_cast<uint32_t>(side);
            plan->height = static_cast<uint32_t>(side);
            return WriteAsset(std::move(*plan), services);
        }

        /// False for a NaN too
        bool IsWithin(double value, double low, double high) {
            return value >= low && value <= high;
        }

        /// The distance from @p point to the outline of the closed polygon @p corners, negative inside it
        float PolygonDistance(Vec2 point, Span<const Vec2> corners) {
            const auto dot = [](Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; };
            float squared = dot(point - corners[0], point - corners[0]);
            float sign = 1.0f;
            for (size_t i = 0, previous = corners.size() - 1; i < corners.size(); previous = i++) {
                const Vec2 edge = corners[previous] - corners[i];
                const Vec2 toPoint = point - corners[i];
                const Vec2 offEdge = toPoint - edge * eastl::clamp(dot(toPoint, edge) / dot(edge, edge), 0.0f, 1.0f);
                squared = eastl::min(squared, dot(offEdge, offEdge));
                // Every edge that a ray from the point crosses flips the side
                const bool belowStart = point.y >= corners[i].y;
                const bool belowEnd = point.y >= corners[previous].y;
                const bool leftOfEdge = edge.x * toPoint.y > edge.y * toPoint.x;
                if ((belowStart && !belowEnd && leftOfEdge) || (!belowStart && belowEnd && !leftOfEdge)) {
                    sign = -sign;
                }
            }
            return sign * std::sqrt(squared);
        }

        /// The corners of a triangle or a star of the outer radius @p radius, pointing up (y grows downwards); empty for the other shapes
        Vector<Vec2> ShapeCorners(AssetMakeKind kind, float radius) {
            Vector<Vec2> corners;
            if (kind == AssetMakeKind::Triangle) {
                corners = {{0.0f, -radius}, {radius, radius}, {-radius, radius}};
            } else if (kind == AssetMakeKind::Star) {
                corners.reserve(kStarCorners);
                for (size_t i = 0; i < kStarCorners; ++i) {
                    const float angle = std::numbers::pi_v<float> * (2.0f * static_cast<float>(i) / static_cast<float>(kStarCorners) - 0.5f);
                    const float reach = i % 2 == 0 ? radius : radius * kStarInnerRadius;
                    corners.push_back({std::cos(angle) * reach, std::sin(angle) * reach});
                }
            }
            return corners;
        }

        /// The signed distance, in pixels, from @p point (of the picture's middle) to the outline of the shape
        float ShapeDistance(AssetMakeKind kind, Vec2 point, float radius, Span<const Vec2> corners) {
            switch (kind) {
                case AssetMakeKind::Circle:
                    return std::hypot(point.x, point.y) - radius;
                case AssetMakeKind::Ring: {
                    const float halfWidth = radius * kRingWidth * 0.5f;
                    return std::abs(std::hypot(point.x, point.y) - (radius - halfWidth)) - halfWidth;
                }
                case AssetMakeKind::Square:
                    return eastl::max(std::abs(point.x), std::abs(point.y)) - radius;
                case AssetMakeKind::Rounded: {
                    const float corner = radius * kCornerRadius;
                    const float x = std::abs(point.x) - (radius - corner);
                    const float y = std::abs(point.y) - (radius - corner);
                    return std::hypot(eastl::max(x, 0.0f), eastl::max(y, 0.0f)) + eastl::min(eastl::max(x, y), 0.0f) - corner;
                }
                default:
                    return PolygonDistance(point, corners);
            }
        }

        /// A square picture of the shape, its edge smoothed over one pixel. The colour channels are the same everywhere, so filtering leaves no dark fringe
        PixelBuffer DrawShape(AssetMakeKind kind, uint32_t size, Color color) {
            const float radius = static_cast<float>(size) * 0.5f;
            const Vector<Vec2> corners = ShapeCorners(kind, radius);
            PixelBuffer image;
            image.width = size;
            image.height = size;
            image.rgba.reserve(static_cast<size_t>(size) * size * sizeof(Color));
            for (uint32_t y = 0; y < size; ++y) {
                for (uint32_t x = 0; x < size; ++x) {
                    const Vec2 point{static_cast<float>(x) + 0.5f - radius, static_cast<float>(y) + 0.5f - radius};
                    const float coverage = eastl::clamp(0.5f - ShapeDistance(kind, point, radius, {corners.data(), corners.size()}), 0.0f, 1.0f);
                    image.rgba.push_back(color.r);
                    image.rgba.push_back(color.g);
                    image.rgba.push_back(color.b);
                    image.rgba.push_back(static_cast<uint8_t>(std::lround(coverage * static_cast<float>(color.a))));
                }
            }
            return image;
        }

        /// Mono samples of the sound, at `kMakeSampleRate`
        Vector<float> Synthesize(AssetMakeKind kind, double pitch, double seconds) {
            const auto count = static_cast<size_t>(std::llround(seconds * kMakeSampleRate));
            Vector<float> samples;
            samples.reserve(count);
            Rng noise(kHitNoiseSeed);
            double phase = 0.0;
            for (size_t i = 0; i < count; ++i) {
                const double time = static_cast<double>(i) / kMakeSampleRate;
                const double progress = static_cast<double>(i) / static_cast<double>(count);
                const double remaining = static_cast<double>(count - 1 - i) / kMakeSampleRate;
                double frequency = pitch;
                double envelope = eastl::min(1.0, eastl::min(time / kAttackSeconds, remaining / kReleaseSeconds));
                if (kind == AssetMakeKind::Hit) {
                    frequency *= 1.0 - kHitPitchFall * progress;
                    envelope *= (1.0 - progress) * (1.0 - progress);
                } else if (kind == AssetMakeKind::Coin && progress >= kCoinJump) {
                    frequency *= kCoinStep;
                    envelope *= (1.0 - progress) / (1.0 - kCoinJump);
                }
                double value = std::sin(phase);
                if (kind == AssetMakeKind::Hit) {
                    value = value * (1.0 - kHitNoise) + (noise.Uniform01() * 2.0 - 1.0) * kHitNoise;
                }
                samples.push_back(static_cast<float>(value * envelope * kPeak));
                phase = std::fmod(phase + 2.0 * std::numbers::pi * frequency / kMakeSampleRate, 2.0 * std::numbers::pi);
            }
            return samples;
        }

    }  // namespace

    bool IsSoundMake(AssetMakeKind kind) {
        return kind >= AssetMakeKind::Beep && kind <= AssetMakeKind::Coin;
    }

    double GetDefaultMakePitch(AssetMakeKind kind) {
        return kind == AssetMakeKind::Hit ? kHitPitch : kind == AssetMakeKind::Coin ? kCoinPitch : kBeepPitch;
    }

    double GetDefaultMakeSeconds(AssetMakeKind kind) {
        return kind == AssetMakeKind::Hit ? kHitSeconds : kind == AssetMakeKind::Coin ? kCoinSeconds : kBeepSeconds;
    }

    std::expected<AssetImported, AssetImportError> MakeAsset(const FileSystem& fileSystem, const AssetMakeRequest& request, const AssetImportServices& services) {
        const auto kind = ReadKind(request.kind);
        if (!kind) {
            return std::unexpected(kind.error());
        }
        const bool sound = IsSoundMake(*kind);
        const bool heightMap = *kind == AssetMakeKind::HeightMap;
        if (const Optional<StringView> member = FindForeignMember(request, *kind)) {
            const StringView takes = heightMap ? "a height map takes size" : sound ? "a sound takes pitch and seconds" : "a picture takes color and size";
            return Refuse(AssetImportCode::InvalidParams, Format("'{}' does not fit a {}: {}", *member, ShownKind(*kind), takes));
        }
        if (heightMap) {
            return MakeHeightMap(fileSystem, request, services);
        }

        const Optional<Color> color = request.color.empty() ? Optional<Color>(kDefaultColor) : UIText::ParseColor(request.color);
        if (!color) {
            return Refuse(AssetImportCode::InvalidParams, Format("The color '{}' is not #RRGGBB, #RRGGBBAA or r,g,b,a", ShownClientText(request.color)));
        }
        const int64_t size = request.size.value_or(kDefaultMakeSize);
        if (size < kMinMakeSize || size > kMaxMakeSize) {
            return Refuse(AssetImportCode::InvalidParams, Format("'size' is {} to {} pixels", kMinMakeSize, kMaxMakeSize));
        }
        const double pitch = request.pitch.value_or(GetDefaultMakePitch(*kind));
        if (!IsWithin(pitch, kMinMakePitch, kMaxMakePitch)) {
            return Refuse(AssetImportCode::InvalidParams, Format("'pitch' is {} to {} Hz", kMinMakePitch, kMaxMakePitch));
        }
        const double seconds = request.seconds.value_or(GetDefaultMakeSeconds(*kind));
        if (!IsWithin(seconds, kMinMakeSeconds, kMaxMakeSeconds)) {
            return Refuse(AssetImportCode::InvalidParams, Format("'seconds' is {} to {}", kMinMakeSeconds, kMaxMakeSeconds));
        }

        auto names = CheckAssetNames(sound ? AssetKind::Sound : AssetKind::Texture, request.folder, request.name, sound ? kSoundExtension : kPictureExtension, request.sprite, services.library);
        if (!names) {
            return std::unexpected(std::move(names.error()));
        }
        auto plan = PlaceAsset(fileSystem, std::move(*names), services.library);
        if (!plan) {
            return std::unexpected(std::move(plan.error()));
        }

        if (sound) {
            const Vector<float> samples = Synthesize(*kind, pitch, seconds);
            auto wav = EncodeWav({samples.data(), samples.size()}, AudioFormat{kMakeSampleRate, 1}, WavSampleFormat::Pcm16);
            if (!wav) {
                return Refuse(AssetImportCode::ImportFailed, Format("The sound could not be encoded: {}", wav.error()));
            }
            plan->bytes = std::move(*wav);
        } else {
            const auto side = static_cast<uint32_t>(size);
            auto png = EncodePng(DrawShape(*kind, side, *color), 0);
            if (!png) {
                return Refuse(AssetImportCode::ImportFailed, Format("The picture could not be encoded: {}", png.error()));
            }
            plan->bytes = std::move(png->bytes);
            plan->width = side;
            plan->height = side;
        }
        return WriteAsset(std::move(*plan), services);
    }

}  // namespace BECore
