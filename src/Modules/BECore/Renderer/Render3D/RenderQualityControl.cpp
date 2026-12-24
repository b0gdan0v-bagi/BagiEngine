#include "RenderQualityControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/ClassMeta.h>
#include <Generated/RenderQualityControl.gen.hpp>

namespace BECore {

    namespace {

        void ReplyState(ControlCall& call, const RenderQuality& quality) {
            RenderQualityAnswer answer;
            answer._level = QualityLevelName(quality.GetLevel());
            answer._default = QualityLevelName(quality.GetDefaultLevel());
            answer._limits = quality.GetLimits();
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

        service.DescribeMethod("render_quality_state", {"The quality level of the 3D picture and what it limits", {}, /*quiet=*/true});
        service.DescribeMethod("render_quality_set", {"Sets the quality level of the 3D picture", {{"level", "string", true, "low, medium or high"}}});
    }

}  // namespace BECore
