#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The curve that turns the linear colour of the HDR target into what the output shows
    CORE_ENUM(Tonemap, uint8_t,
              None,  ///< no HDR target: the 3D pass draws straight into the output, which clips what is brighter than 1
              Aces,  ///< ACES in the fit of Stephen Hill: a steep, saturated look
              Agx)   ///< AgX in a polynomial fit: softer highlights that desaturate towards white

    constexpr uint32_t kMaxBloomLevels = 8;  ///< the most levels BloomSettings::levels asks for; the chain makes fewer when the output is small

    /// The bloom of a picture (BloomChain): a halo of what is brighter than the threshold, added into the HDR target before the tonemap
    struct BloomSettings {
        float strength = 0.0f;   ///< a factor of the halo, above 0; 0 or less is off
        float threshold = 1.0f;  ///< linear light: what is darker adds nothing
        float knee = 0.5f;       ///< 0 to 1: the width of the soft transition below the threshold, as a share of the threshold
        uint32_t levels = 5;     ///< 1 to kMaxBloomLevels: each level doubles the radius of the halo
    };

    constexpr float kMaxDepthOfFieldBlur = 0.05f;  ///< the largest DepthOfFieldSettings::maxBlur; more is cut to it

    /// The depth of field of a picture (DepthOfFieldChain): what is before and behind the focus is blurred in the HDR target, before the bloom and
    /// the tonemap. Off when any of the three is not above 0 or is not a number
    struct DepthOfFieldSettings {
        float aperture = 0.0f;        ///< the diameter of the lens in world units, above 0; 0 or less is off
        float focusDistance = 10.0f;  ///< the view depth of the plane that is sharp, in world units
        float maxBlur = 0.02f;        ///< the largest radius of the blur, as a share of the picture's height, at most kMaxDepthOfFieldBlur
    };

    /// The colour grading by a lookup table (LdrChain)
    struct GradeSettings {
        IntrusivePtr<ITexture> lut;  ///< a strip of N x N x N colours (`IsLutStrip()`), a data texture; empty or another shape is no grading
        float strength = 1.0f;       ///< 0 to 1: how much of the table's colour replaces the picture's; 0 or less is off
    };

    /// The darkening of the corners (LdrChain)
    struct VignetteSettings {
        float strength = 0.0f;  ///< 0 to 1: how dark the corners get; 0 or less is off
        float radius = 0.5f;    ///< 0 to 1: where the darkening starts, as a share of the distance from the centre to the corner
    };

    /// The steps after the tonemap, on the 8-bit picture (LdrChain): the grade, then FXAA. Each is off by default and free when off
    struct LdrSettings {
        bool fxaa = false;  ///< smooths the edges the luma shows
        GradeSettings grade;
        VignetteSettings vignette;
    };

    /// Temporal anti-aliasing: each picture is blended with the pictures before it, which follows them by the motion vectors. Off by default and
    /// free when off
    struct TemporalAaSettings {
        bool enabled = false;
        float sharpness = 0.25f;  ///< 0 to 1: how much of the softness of the blend is sharpened back
    };

    constexpr float kMaxMotionBlurLength = 0.1f;  ///< the largest MotionBlurSettings::maxLength; more is cut to it

    /// The motion blur of a picture (MotionBlurChain): what moved on screen since the previous moment is smeared along its way in the HDR target,
    /// before the bloom and the tonemap. Off when either is not above 0 or is not a number, and free when off (IsMotionBlurOn())
    struct MotionBlurSettings {
        float strength = 0.0f;    ///< the share of 1/60 s the shutter is open: at 1 the streak is what moved on screen in that time, above 1 exaggerates
        float maxLength = 0.05f;  ///< the longest streak, as a share of the picture's height, at most kMaxMotionBlurLength
    };

    /// What the post chain shows of a Scene3D: its picture, or in its place what the lit pass's depth or the motion vectors say, to look at
    CORE_ENUM(PostView, uint8_t,
              Picture,  ///< the tonemapped picture with its steps
              Depth,    ///< the linear depth as a grey: black at the near plane, white at the far one and where nothing is
              Normals,  ///< the view normals made of the depth, as n * 0.5 + 0.5; black where nothing is
              Motion)   ///< the motion vectors in red and green, as 0.5 + motion * kMotionViewScale; mid grey where nothing moves

    /// What the post chain does with the picture of a Scene3D (PostChain)
    struct PostSettings {
        Tonemap tonemap = Tonemap::None;
        float exposure = 1.0f;              ///< a factor of the linear colour before the curve, above 0
        BloomSettings bloom;                ///< read only with a tonemap, and only when bloom.strength is above 0
        LdrSettings ldr;                    ///< read only with a tonemap, and each step only when it asks for something
        PostView view = PostView::Picture;  ///< read only with a tonemap; another view replaces the tonemap and every step of the chain
        DepthOfFieldSettings depthOfField;  ///< read only with a tonemap, and only when it is on
        TemporalAaSettings taa;             ///< read only with a tonemap
        MotionBlurSettings motionBlur;      ///< read only with a tonemap, and only when it is on
    };

}  // namespace BECore
