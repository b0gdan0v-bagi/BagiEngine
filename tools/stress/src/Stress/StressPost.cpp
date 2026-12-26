#include "StressPost.h"

namespace BECore::Stress {

    namespace {

        constexpr float kBloomStrength = 0.3f;
        constexpr float kBloomThreshold = 1.0f;
        constexpr float kBloomKnee = 0.5f;
        constexpr uint32_t kBloomLevels = 5;
        constexpr float kVignetteStrength = 0.4f;
        constexpr float kVignetteRadius = 0.5f;
        constexpr float kOcclusionStrength = 1.0f;
        constexpr float kOcclusionRadius = 0.5f;
        // A lens focused across the middle of the field of the cubes and the crowd, wide: all but a thin band of the field is blurred on either side of it
        constexpr float kDofAperture = 1.0f;
        constexpr float kDofFocusDistance = 14.0f;
        constexpr float kDofMaxBlur = 0.02f;
        // Far longer than a camera's shutter: the turning cubes move under a pixel between two frames, and the blur has to have work to do
        constexpr float kMotionBlurStrength = 16.0f;
        constexpr float kGradeCurve = 0.4f;  // how much of the smoothstep replaces the identity
        constexpr float kMaxByte = 255.0f;
        constexpr uint32_t kBytesPerPixel = 4;
        constexpr uint8_t kOpaque = 255;

        float Grade(float value) {
            const float smooth = value * value * (3.0f - 2.0f * value);
            return value + kGradeCurve * (smooth - value);
        }

        uint8_t ToByte(float value) {
            return static_cast<uint8_t>(value * kMaxByte + 0.5f);
        }

    }  // namespace

    PostSettings MakePostSettings(const StressPost& post) {
        PostSettings settings;
        if (post.tonemap) {
            settings.tonemap = Tonemap::Aces;
        }
        if (post.bloom) {
            settings.bloom = BloomSettings{kBloomStrength, kBloomThreshold, kBloomKnee, kBloomLevels};
        }
        settings.ldr.fxaa = post.fxaa;
        if (post.vignette) {
            settings.ldr.vignette = VignetteSettings{kVignetteStrength, kVignetteRadius};
        }
        if (post.dof) {
            settings.depthOfField = DepthOfFieldSettings{kDofAperture, kDofFocusDistance, kDofMaxBlur};
        }
        settings.taa.enabled = post.taa;
        if (post.motionBlur) {
            settings.motionBlur.strength = kMotionBlurStrength;
        }
        settings.view = post.view;
        return settings;
    }

    ScreenReflectionSettings MakeScreenReflectionSettings(const StressPost& post) {
        return {.strength = post.screenReflections ? 1.0f : 0.0f};
    }

    AmbientOcclusionSettings MakeAmbientOcclusionSettings(Optional<AmbientOcclusionQuality> quality) {
        if (!quality) {
            return {};
        }
        return {.strength = kOcclusionStrength, .radius = kOcclusionRadius, .quality = *quality};
    }

    Vector<uint8_t> MakeLutPixels() {
        constexpr uint32_t side = kStressLutSize;
        constexpr float last = static_cast<float>(side - 1);
        Vector<uint8_t> pixels;
        pixels.reserve(side * side * side * kBytesPerPixel);
        for (uint32_t green = 0; green < side; ++green) {
            for (uint32_t blue = 0; blue < side; ++blue) {
                for (uint32_t red = 0; red < side; ++red) {
                    pixels.push_back(ToByte(Grade(static_cast<float>(red) / last)));
                    pixels.push_back(ToByte(Grade(static_cast<float>(green) / last)));
                    pixels.push_back(ToByte(Grade(static_cast<float>(blue) / last)));
                    pixels.push_back(kOpaque);
                }
            }
        }
        return pixels;
    }

}  // namespace BECore::Stress
