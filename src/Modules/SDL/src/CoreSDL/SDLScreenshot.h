#pragma once

#include <BECore/Control/ControlCall.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scenario/ScenarioPicture.h>

namespace BECore {

    class ControlService;

    /// Longest side, in pixels, of the picture that `screenshot` returns when the client does not ask for another size
    inline constexpr uint32_t kDefaultScreenshotSize = 1024;

    /// The range of the `maxSize` parameter of `screenshot`
    inline constexpr uint32_t kMinScreenshotSize = 16;
    inline constexpr uint32_t kMaxScreenshotSize = 4096;

    /// Error codes of `screenshot` (the parameter errors are ControlErrors::kInvalidParams)
    namespace ScreenshotErrors {
        inline constexpr StringView kCaptureFailed = "capture_failed";
    }  // namespace ScreenshotErrors

    /// A picture as a PNG file in memory
    struct PngImage {
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<uint8_t> bytes;
    };

    /// The camera of a 3D shot of `viewport_screenshot`
    struct ScreenshotCamera {
        BE_CLASS(ScreenshotCamera)

        BE_REFLECT_FIELD Vector<float> position;
        BE_REFLECT_FIELD Vector<float> target;
    };

    /// The answer of `screenshot` and `viewport_screenshot`; the string is moved in, so a picture of megabytes is not copied into a DOM
    struct ScreenshotAnswer {
        BE_CLASS(ScreenshotAnswer)

        BE_REFLECT_FIELD Optional<ScreenshotCamera> camera;
        BE_REFLECT_FIELD Optional<uint32_t> columns;  ///< of a strip, as `every` and `frames`
        BE_REFLECT_FIELD Optional<uint32_t> every;
        BE_REFLECT_FIELD Optional<uint32_t> frames;
        BE_REFLECT_FIELD uint32_t height = 0;
        BE_REFLECT_FIELD Optional<String> note;  ///< what the picture lacks (MakeUndrawn3DNote())
        BE_REFLECT_FIELD String png_base64;
        BE_REFLECT_FIELD uint32_t width = 0;
    };

    /**
     * @brief Encodes @p image as PNG, scaled down first when its longer side is above @p maxSide.
     *
     * The proportions are kept and the picture is never scaled up. @p maxSide of 0 means no scaling. Fails for an image
     * that is empty or whose pixels do not fill `width * height * 4` bytes.
     */
    [[nodiscard]] std::expected<PngImage, String> EncodePng(const PixelBuffer& image, uint32_t maxSide);

    /// The decoder and encoder a run of scenarios compares pictures with
    [[nodiscard]] ScenarioPictureCodec MakeScenarioPictureCodec();

    /**
     * @brief Calls @p done at the end of the frame, or of a later one: of the first at whose end @p answered says true, and at the latest
     * @p lateFrames after it (IRenderer::GetMaxCaptureDelayFrames()), so a renderer that never answers does not hang the call.
     *
     * The frames are of zero seconds on the manual clock. @p done has to answer the call.
     */
    void DeferUntilCaptured(ControlCall& call, uint32_t lateFrames, MoveOnlyFunction<bool()> answered, ControlCall::DoneFn done);

    /**
     * @brief Registers the `screenshot` method of the control API in @p service.
     *
     * | Params | Result |
     * |--------|--------|
     * | `{"maxSize"}` (optional: the longer side of the picture, within kMinScreenshotSize and kMaxScreenshotSize) | `{"width", "height", "png_base64", "note"?}` |
     *
     * The picture is what the renderer presents at the end of one frame that has a clock step of zero seconds: on the manual
     * clock that is a frame of its own, on the real clock the frame in which the request is handled. Nothing moves in it, so
     * a screenshot after an action shows the action's result. A renderer that answers later makes the call wait for more such
     * frames (DeferUntilCaptured()). `capture_failed` when the renderer cannot read its output back or no frame was
     * presented. The method looks the renderer up on every call.
     */
    void RegisterScreenshotControl(ControlService& service);

}  // namespace BECore
