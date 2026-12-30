#include "RenderQualityControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/ClassMeta.h>
#include <Generated/RenderQualityControl.gen.hpp>

namespace BECore {

    namespace {

        /// The names of the platforms in `render_quality_preview`
        struct PlatformNames {
            static constexpr auto desktop = "desktop"_intern;
            static constexpr auto android = "android"_intern;
            static constexpr auto ios = "ios"_intern;
            static constexpr auto web = "web"_intern;
        };

        PoolString PlatformName(RenderPlatform platform) {
            switch (platform) {
                case RenderPlatform::Desktop:
                    return PlatformNames::desktop;
                case RenderPlatform::Android:
                    return PlatformNames::android;
                case RenderPlatform::Ios:
                    return PlatformNames::ios;
                case RenderPlatform::Web:
                    return PlatformNames::web;
            }
            return PlatformNames::desktop;
        }

        Optional<RenderPlatform> FindPlatform(StringView name) {
            for (const RenderPlatform platform : EnumUtils<RenderPlatform>::Values()) {
                if (name == PlatformName(platform).ToStringView()) {
                    return platform;
                }
            }
            return std::nullopt;
        }

        void FillState(RenderQualityAnswer& answer, const RenderQuality& quality) {
            answer._level = QualityLevelName(quality.GetLevel());
            answer._default = QualityLevelName(quality.GetDefaultLevel());
            if (const Optional<QualityLevel> preview = quality.GetPreview()) {
                answer._preview = QualityLevelName(*preview);
            }
            answer._limits = quality.GetLimits();
        }

        void ReplyState(ControlCall& call, const RenderQuality& quality) {
            RenderQualityAnswer answer;
            FillState(answer, quality);
            call.ReplyObject(answer);
        }

        void HandlePreview(ControlCall& call, RenderQuality& quality) {
            const JsonView params = call.Params();
            static constexpr StringView kNames[] = {"level", "platform"};
            if (const Optional<ControlError> unknown = CheckParamNames(params, "render_quality_preview", kNames)) {
                call.Fail(*unknown);
                return;
            }
            const bool hasLevel = FindGivenParam(params, "level").has_value();
            const bool hasPlatform = FindGivenParam(params, "platform").has_value();
            if (hasLevel && hasPlatform) {
                call.Fail(ControlErrors::kInvalidParams, "give 'level' or 'platform', not both");
                return;
            }
            if (hasLevel) {
                const auto name = GetParamString(params, "level");
                const bool off = name && StringView(*name) == "off";
                const Optional<QualityLevel> level = name && !off ? FindQualityLevel(StringView(*name)) : std::nullopt;
                if (!off && !level) {
                    call.Fail(ControlErrors::kInvalidParams, "'level' has to be \"low\", \"medium\", \"high\" or \"off\"");
                    return;
                }
                quality.SetPreview(level);
            }
            if (hasPlatform) {
                const auto name = GetParamString(params, "platform");
                const Optional<RenderPlatform> platform = name ? FindPlatform(StringView(*name)) : std::nullopt;
                if (!platform) {
                    call.Fail(ControlErrors::kInvalidParams, "'platform' has to be \"desktop\", \"android\", \"ios\" or \"web\"");
                    return;
                }
                quality.SetPreview(quality.GetDefaultLevel(*platform));
            }
            RenderQualityPreviewAnswer answer;
            FillState(answer, quality);
            answer._platforms._desktop = QualityLevelName(quality.GetDefaultLevel(RenderPlatform::Desktop));
            answer._platforms._android = QualityLevelName(quality.GetDefaultLevel(RenderPlatform::Android));
            answer._platforms._ios = QualityLevelName(quality.GetDefaultLevel(RenderPlatform::Ios));
            answer._platforms._web = QualityLevelName(quality.GetDefaultLevel(RenderPlatform::Web));
            call.ReplyObject(answer);
        }

        void HandleSet(ControlCall& call, RenderQuality& quality) {
            const auto name = GetParamString(call.Params(), "level");
            const Optional<QualityLevel> level = name ? FindQualityLevel(StringView(*name)) : std::nullopt;
            if (!level) {
                call.Fail(ControlErrors::kInvalidParams, "'level' has to be \"low\", \"medium\" or \"high\"");
                return;
            }
            quality.SetLevel(*level);
            ReplyState(call, quality);
        }

    }  // namespace

    void RegisterRenderQualityControl(ControlService& service, RenderQuality& quality) {
        service.RegisterHandler("render_quality_state", [&quality](ControlCall& call) { ReplyState(call, quality); });
        service.RegisterHandler("render_quality_set", [&quality](ControlCall& call) { HandleSet(call, quality); });

        service.RegisterHandler("render_quality_preview", [&quality](ControlCall& call) { HandlePreview(call, quality); });

        service.DescribeMethod("render_quality_state", {"The quality level of the 3D picture and what it limits", {}, /*quiet=*/true});
        service.DescribeMethod("render_quality_set", {"Sets the quality level of the 3D picture", {{"level", "string", true, "low, medium or high"}}});
        service.DescribeMethod("render_quality_preview", {"Draws with another quality level until turned off, without changing the app's level",
                                                          {{"level", "string", false, "low, medium, high or off"}, {"platform", "string", false, "desktop, android, ios or web"}}});
    }

}  // namespace BECore
