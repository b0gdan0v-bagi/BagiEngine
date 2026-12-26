#include <BECore/Control/ControlService.h>
#include <BECore/DecodePng.h>
#include <BECore/File/File.h>
#include <BECore/Utils/Base64.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/Export/Device/ExportDevice.h>
#include <Widgets/Export/Device/ExportDeviceControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ExportDeviceControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _control.Register(_service, _device);
            }

            void Post(StringView params = {}) {
                _reply = ControlReply();
                _service.Post(MakeRequestText(1, "device_screenshot", params), [this](const String& text) { _reply = ControlReply(StringView(text)); });
                _service.Drain();
            }

            /// A run that ended with a picture of 128 x 64, its report being @p report
            void EndRun(StringView report) {
                const String path = _folder.PathOf("export-device.png");
                PixelBuffer screen{128, 64, Vector<uint8_t>(size_t{128} * 64 * 4, 255)};
                const PngImage png = Require(EncodePng(screen, 0));
                auto file = File::Open(path, FileMode::Write);
                ASSERT_TRUE(file.has_value()) << file.error().c_str();
                ASSERT_TRUE(file->Write(StringView(reinterpret_cast<const char*>(png.bytes.data()), png.bytes.size())).has_value());
                ASSERT_TRUE(file->Close().has_value());
                _device.BeginRun(path);
                _device.EndRun(report);
            }

            TestTempFolder _folder{"export_device_control"};
            ExportDevice _device;
            ControlService _service;
            ExportDeviceControl _control;
            ControlReply _reply;
        };

    }  // namespace

    TEST_F(ExportDeviceControlTest, WithoutAPictureOfARunThereIsNone) {
        Post();
        EXPECT_EQ(_reply.ErrorCode(), "no_device_screenshot");

        // A run that goes has not taken its picture yet
        _device.BeginRun(_folder.PathOf("export-device.png"));
        Post();
        EXPECT_EQ(_reply.ErrorCode(), "no_device_screenshot");
    }

    TEST_F(ExportDeviceControlTest, ThePictureOfTheLastRunIsScaledAsAScreenshotAndAnEmulatorIsNoted) {
        ASSERT_NO_FATAL_FAILURE(EndRun(R"({"screenshot": "x.png", "note": "an emulator"})"));

        Post(R"({"maxSize":32})");

        ASSERT_TRUE(_reply.IsOk()) << _reply.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(_reply.Result(), "note"), "an emulator");
        Vector<uint8_t> png;
        ASSERT_TRUE(Base64Decode(StringOf(_reply.Result(), "png_base64"), png));
        const PixelBuffer decoded = DecodePng(png);
        EXPECT_EQ(decoded.width, 32u);
        EXPECT_EQ(decoded.height, 16u);
    }

}  // namespace BECore::Tests
