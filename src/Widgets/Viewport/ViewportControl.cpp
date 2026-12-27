#include "ViewportControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Utils/Base64.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportSheet.h>

namespace BECore {

    namespace {

        constexpr StringView kMethod = "viewport_screenshot";

        /// The pictures of one call: a strip, or with `frames` 1 the single one
        struct Strip : RefCounted {
            uint32_t frames = 1;
            uint32_t every = kDefaultStripEvery;
            uint32_t maxSize = kDefaultScreenshotSize;
            Optional<ViewportShot> shot;  ///< read once, so the camera of a strip stands still
            Vector<PixelBuffer> pictures;
            Optional<Camera3D> camera;
            IntrusivePtr<ViewportCaptureSlot::Life> life;
        };

        std::expected<void, ControlError> ReadStrip(JsonView params, Strip& strip) {
            if (!FindParam(params, "frames")) {
                if (FindParam(params, "every")) {
                    return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), "'every' is only for 'frames'"});
                }
                return {};
            }
            const Optional<int64_t> frames = GetParamInt(params, "frames");
            if (!frames || *frames < kMinStripFrames || *frames > kMaxStripFrames) {
                return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("'frames' has to be an integer from {} to {}", kMinStripFrames, kMaxStripFrames)});
            }
            strip.frames = static_cast<uint32_t>(*frames);
            if (FindParam(params, "every")) {
                const Optional<int64_t> every = GetParamInt(params, "every");
                if (!every || *every < 1 || *every > kMaxStripEvery) {
                    return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("'every' has to be an integer from 1 to {}", kMaxStripEvery)});
                }
                strip.every = static_cast<uint32_t>(*every);
            }
            if ((strip.frames - 1) * strip.every > kMaxStripSpan) {
                return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("a strip spans at most {} frames: (frames - 1) * every", kMaxStripSpan)});
            }
            return {};
        }

        void AnswerStrip(ControlCall& call, Strip& strip) {
            const bool isStrip = strip.frames > 1;
            const PixelBuffer sheet = isStrip ? MakeSheet({strip.pictures.data(), strip.pictures.size()}) : PixelBuffer{};
            std::expected<ScreenshotAnswer, ControlError> answer = EncodeViewportPicture(isStrip ? sheet : strip.pictures.front(), strip.maxSize);
            if (!answer) {
                call.Fail(answer.error());
                return;
            }
            if (strip.camera) {
                answer->camera = ScreenshotCamera{};
                answer->camera->position = {strip.camera->position.x, strip.camera->position.y, strip.camera->position.z};
                answer->camera->target = {strip.camera->target.x, strip.camera->target.y, strip.camera->target.z};
            }
            if (isStrip) {
                answer->columns = std::min(strip.frames, kSheetColumns);
                answer->every = strip.every;
                answer->frames = strip.frames;
            }
            answer->note = FindUndrawn3DNote();
            call.ReplyObject(*answer);
        }

        /// Asks the slot for the next picture of @p strip and defers @p call until it came; the strip answers after its last one
        void TakePicture(ControlCall& call, ControlService& service, ViewportCaptureSlot& slot, const IntrusivePtr<Strip>& strip);

        /// Lets the app advance `every` frames between two pictures
        void AdvanceStrip(ControlCall& call, ControlService& service, ViewportCaptureSlot& slot, const IntrusivePtr<Strip>& strip) {
            const PlayPause* const pause = service.GetPause();
            const bool isHeld = service.IsManualClock() || (pause != nullptr && pause->IsPaused());
            // A running app also advances in the frame that takes the picture
            const uint32_t wait = isHeld ? strip->every : strip->every - 1;
            const auto next = [&service, &slot, strip](ControlCall& again) {
                if (strip->life->isGone) {
                    again.Fail(ViewportControlErrors::kNotShown, "the Viewport is gone");
                } else if (CoreManager::GetPlaySession().IsEditing()) {
                    again.Fail(ViewportControlErrors::kNotPlaying, "the Play was stopped during the strip");
                } else {
                    TakePicture(again, service, slot, strip);
                }
            };
            if (wait == 0) {
                next(call);
                return;
            }
            service.DeferSteppedFrames(call, wait, kDefaultStepSeconds, next);
        }

        void TakePicture(ControlCall& call, ControlService& service, ViewportCaptureSlot& slot, const IntrusivePtr<Strip>& strip) {
            const IntrusivePtr<ViewportCaptureOutcome> outcome = New<ViewportCaptureOutcome>();
            Optional<ViewportShot> shot = strip->shot;
            if (shot) {
                shot->outcome = outcome;
            }
            const bool held =
                slot.Request([outcome](CaptureResult result) { outcome->result = std::move(result); }, [outcome](StringView reason) { outcome->refusal = String(reason); }, std::move(shot));
            if (!held) {
                call.Fail(ViewportControlErrors::kCaptureBusy, "another capture waits for the Viewport's next scene pass");
                return;
            }
            // The call is handled before the widgets update, so the Viewport's pass of this frame (or of the next, when the call came between frames) takes the request and the
            // renderer answers at its present, ahead of the end of that frame, or some frames after it (GetMaxCaptureDelayFrames())
            const auto& renderer = CoreManager::GetRenderer();
            const uint32_t lateFrames = renderer ? renderer->GetMaxCaptureDelayFrames() : 0;
            const auto answered = [outcome]() { return outcome->result.has_value() || outcome->refusal.has_value(); };
            DeferUntilCaptured(call, lateFrames, answered, [&service, &slot, strip, outcome](ControlCall& done) {
                std::expected<PixelBuffer, ControlError> picture = TakeViewportPicture(*outcome);
                if (!picture) {
                    done.Fail(picture.error());
                    return;
                }
                strip->pictures.push_back(std::move(*picture));
                strip->camera = outcome->camera;
                if (strip->pictures.size() < strip->frames) {
                    AdvanceStrip(done, service, slot, strip);
                    return;
                }
                AnswerStrip(done, *strip);
            });
        }

        void HandleViewportScreenshot(ControlCall& call, ControlService& service, ViewportCaptureSlot& slot) {
            const std::expected<uint32_t, ControlError> maxSize = ParseViewportMaxSize(call.Params());
            if (!maxSize) {
                call.Fail(maxSize.error());
                return;
            }
            const IntrusivePtr<Strip> strip = New<Strip>();
            strip->maxSize = *maxSize;
            strip->life = slot.GetLife();
            if (const std::expected<void, ControlError> read = ReadStrip(call.Params(), *strip); !read) {
                call.Fail(read.error());
                return;
            }
            std::expected<Optional<ViewportShot>, ControlError> shot = ReadViewportShot(call.Params());
            if (!shot) {
                call.Fail(shot.error());
                return;
            }
            strip->shot = std::move(*shot);
            if (strip->frames > 1 && CoreManager::GetPlaySession().IsEditing()) {
                call.Fail(ViewportControlErrors::kNotPlaying, "a strip shows the app moving: press Play first");
                return;
            }
            TakePicture(call, service, slot, strip);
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

    std::expected<PixelBuffer, ControlError> TakeViewportPicture(ViewportCaptureOutcome& outcome) {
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
        return std::move(**outcome.result);
    }

    std::expected<ScreenshotAnswer, ControlError> EncodeViewportPicture(const PixelBuffer& picture, uint32_t maxSize) {
        const std::expected<PngImage, String> png = EncodePng(picture, maxSize);
        if (!png) {
            return std::unexpected(ControlError{String(ScreenshotErrors::kCaptureFailed), png.error()});
        }
        ScreenshotAnswer answer;
        answer.height = png->height;
        answer.png_base64 = Base64Encode(Span<const uint8_t>(png->bytes.data(), png->bytes.size()));
        answer.width = png->width;
        return answer;
    }

    void RegisterViewportControl(ControlService& service, ViewportCaptureSlot& slot) {
        service.RegisterHandler(kMethod, [&service, &slot](ControlCall& call) { HandleViewportScreenshot(call, service, slot); });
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
