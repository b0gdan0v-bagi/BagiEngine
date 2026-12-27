#include "ViewportControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Utils/Base64.h>
#include <Widgets/Viewport/ViewportCapture.h>

namespace BECore {

    namespace {

        constexpr StringView kMethod = "viewport_screenshot";

        void HandleViewportScreenshot(ControlCall& call, ViewportCaptureSlot& slot) {
            const std::expected<uint32_t, ControlError> maxSize = ParseViewportMaxSize(call.Params());
            if (!maxSize) {
                call.Fail(maxSize.error());
                return;
            }
            std::expected<Optional<ViewportShot>, ControlError> shot = ReadViewportShot(call.Params());
            if (!shot) {
                call.Fail(shot.error());
                return;
            }
            const IntrusivePtr<ViewportCaptureOutcome> outcome = New<ViewportCaptureOutcome>();
            if (*shot) {
                (*shot)->outcome = outcome;
            }
            const bool held =
                slot.Request([outcome](CaptureResult result) { outcome->result = std::move(result); }, [outcome](StringView reason) { outcome->refusal = String(reason); }, std::move(*shot));
            if (!held) {
                call.Fail(ViewportControlErrors::kCaptureBusy, "another capture waits for the Viewport's next scene pass");
                return;
            }
            // The call is handled before the widgets update, so the Viewport's pass of this frame (or of the next, when the call came between frames) takes the request and the
            // renderer answers at its present, ahead of the end of that frame, or some frames after it (GetMaxCaptureDelayFrames())
            const auto& renderer = CoreManager::GetRenderer();
            const uint32_t lateFrames = renderer ? renderer->GetMaxCaptureDelayFrames() : 0;
            const auto answered = [outcome]() { return outcome->result.has_value() || outcome->refusal.has_value(); };
            DeferUntilCaptured(call, lateFrames, answered, [outcome, size = *maxSize](ControlCall& done) {
                std::expected<ScreenshotAnswer, ControlError> answer = AnswerViewportCapture(*outcome, size);
                if (!answer) {
                    done.Fail(answer.error());
                    return;
                }
                answer->note = FindUndrawn3DNote();
                done.ReplyObject(*answer);
            });
        }

    }  // namespace

    std::expected<uint32_t, ControlError> ParseViewportMaxSize(JsonView params) {
        if (!FindParam(params, "maxSize")) {
            return kDefaultScreenshotSize;
        }
        const Optional<int64_t> requested = GetParamInt(params, "maxSize");
        if (!requested || *requested < kMinScreenshotSize || *requested > kMaxScreenshotSize) {
            return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("'maxSize' has to be an integer from {} to {}", kMinScreenshotSize, kMaxScreenshotSize)});
        }
        return static_cast<uint32_t>(*requested);
    }

    std::expected<ScreenshotAnswer, ControlError> AnswerViewportCapture(ViewportCaptureOutcome& outcome, uint32_t maxSize) {
        if (outcome.refusal) {
            return std::unexpected(ControlError{String(ViewportControlErrors::kNotShown), *outcome.refusal});
        }
        if (!outcome.result) {
            return std::unexpected(ControlError{String(ScreenshotErrors::kCaptureFailed), "the Viewport took no scene pass in this frame"});
        }
        if (!*outcome.result) {
            return std::unexpected(ControlError{String(ScreenshotErrors::kCaptureFailed), outcome.result->error()});
        }
        MakeCaptureOpaque(**outcome.result);
        const std::expected<PngImage, String> png = EncodePng(**outcome.result, maxSize);
        if (!png) {
            return std::unexpected(ControlError{String(ScreenshotErrors::kCaptureFailed), png.error()});
        }
        ScreenshotAnswer answer;
        answer.height = png->height;
        answer.png_base64 = Base64Encode(Span<const uint8_t>(png->bytes.data(), png->bytes.size()));
        if (const Optional<Camera3D>& camera = outcome.camera) {
            answer.camera = ScreenshotCamera{};
            answer.camera->position = {camera->position.x, camera->position.y, camera->position.z};
            answer.camera->target = {camera->target.x, camera->target.y, camera->target.z};
        }
        answer.width = png->width;
        return answer;
    }

    void RegisterViewportControl(ControlService& service, ViewportCaptureSlot& slot) {
        service.RegisterHandler(kMethod, [&slot](ControlCall& call) { HandleViewportScreenshot(call, slot); });
        service.DescribeMethod(
            kMethod,
            {"A PNG of the Viewport's render target after its next scene pass, as base64: what the app draws, none of the editor's drawing over it (not the window: that is `screenshot`). With a "
             "camera (`position` and `target`, or `node`) or `ui` false it is a picture of its own, which the Viewport does not show and which changes nothing",
             {{"maxSize", "integer", false, Format("The longer side in pixels, {} to {} (default {})", kMinScreenshotSize, kMaxScreenshotSize, kDefaultScreenshotSize)},
              {"node", "string", false, "A node to frame, a path or an id: a 3D one by its meshes and models, a 2D one by its box"},
              {"position", "array", false, "Where the 3D camera stands, [x, y, z]; with `target`"},
              {"target", "array", false, "The point it looks at, [x, y, z]; with `position`"},
              {"ui", "boolean", false, "False leaves out the canvases that are not in the world (default true)"},
              {"view", "string", false, "Where the camera stands for a 3D `node`: corner (default), front (+Z), back, left, right or top, in world axes"}},
             /*quiet=*/true});
    }

    void UnregisterViewportControl(ControlService& service) {
        service.UnregisterHandler(kMethod);
    }

}  // namespace BECore
