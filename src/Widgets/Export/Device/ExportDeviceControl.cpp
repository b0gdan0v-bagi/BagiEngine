#include "ExportDeviceControl.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Utils/Base64.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/Export/Device/ExportDevice.h>
#include <Widgets/Viewport/ViewportControl.h>

namespace BECore {

    namespace {

        constexpr StringView kMethod = "device_screenshot";

        void HandleDeviceScreenshot(ControlCall& call, const ExportDevice& device) {
            const std::expected<uint32_t, ControlError> maxSize = ParseViewportMaxSize(call.Params());
            if (!maxSize) {
                call.Fail(maxSize.error());
                return;
            }
            if (device.GetScreenshot().empty()) {
                call.Fail(ControlError{String(ExportDeviceControlErrors::kNoScreenshot), String("no run on a device has taken a picture: run export.runOnDevice and wait for its job")});
                return;
            }
            std::expected<RgbaImage, String> image = ReadImageFile(Path(device.GetScreenshot()));
            if (!image) {
                call.Fail(ControlError{String(ScreenshotErrors::kCaptureFailed), std::move(image.error())});
                return;
            }
            const PixelBuffer pixels{image->width, image->height, std::move(image->pixels)};
            const std::expected<PngImage, String> png = EncodePng(pixels, *maxSize);
            if (!png) {
                call.Fail(ControlError{String(ScreenshotErrors::kCaptureFailed), png.error()});
                return;
            }
            ScreenshotAnswer answer;
            answer.height = png->height;
            if (!device.GetNote().empty()) {
                answer.note = device.GetNote();
            }
            answer.png_base64 = Base64Encode(Span<const uint8_t>(png->bytes.data(), png->bytes.size()));
            answer.width = png->width;
            call.ReplyObject(answer);
        }

    }  // namespace

    ExportDeviceControl::~ExportDeviceControl() {
        if (_service != nullptr) {
            _service->UnregisterHandler(kMethod);
        }
    }

    void ExportDeviceControl::Register(ControlService& service, const ExportDevice& device) {
        _service = &service;
        service.RegisterHandler(kMethod, [&device](ControlCall& call) { HandleDeviceScreenshot(call, device); });
        service.DescribeMethod(kMethod, {"A PNG of the screen of the device at the end of the last export.runOnDevice, as base64, with a note for an emulator",
                                         {{"maxSize", "integer", false, Format("The longer side in pixels, {} to {} (default {})", kMinScreenshotSize, kMaxScreenshotSize, kDefaultScreenshotSize)}},
                                         /*quiet=*/true});
    }

}  // namespace BECore
